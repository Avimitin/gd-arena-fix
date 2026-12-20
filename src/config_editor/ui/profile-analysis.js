// The native writer sanitizes names and emits six unquoted fields per row.
// Only use numeric payloads for counters we plot. Other rows can contain packed uint64 values.
function readCapture(text) {
    const lines = text.trimEnd().split(/\r?\n/);
    if (lines[0] !== "start_us,end_us,tid,event,a,b" || lines.length < 5 || lines.length > 132000)
        throw Error("format");
    const groups = new Map(), meta = [];
    let session, count = 0, dropped;
    for (let i = 1; i < lines.length; ++i) {
        const cols = lines[i].split(",");
        const [start, end, tid, name, a, b] = cols;
        if (cols.length !== 6 || !name || name.length > 512 ||
            ![start, end, tid, a, b].every(n => /^\d{1,20}$/.test(n)) ||
            ![+start, +end, +tid].every(Number.isSafeInteger) || +end < +start)
            throw Error("row");
        const row = {start:+start, end:+end, tid:+tid, a:+a, b:+b};
        if (i === 1) {
            if (name !== "Session" || !row.tid || !row.b || row.b > 0xffffffff) throw Error("session");
            session = row;
        } else if (i === lines.length - 1) {
            if (name !== "End" || row.tid || row.a !== count) throw Error("footer");
            dropped = row.b;
        } else if (name === "End" || name === "Session") {
            throw Error("incomplete");
        } else if (!row.tid) {
            meta.push({name, ...row});
        } else {
            if (!groups.has(name)) groups.set(name, []);
            groups.get(name).push(row);
            ++count;
        }
        if (meta.length > 256 || groups.size > 256 || count > 131072) throw Error("limit");
    }
    for (const rows of groups.values()) rows.sort((a,b) => a.start - b.start);
    return {session, groups, dropped, meta};
}

function resourceSeries(groups, origin) {
    const series = [];
    function sample(id, name, unit, value) {
        const rows = groups.get(name) || [], points = [];
        let peak = 0, sum = 0;
        for (let i = 0; i < rows.length; ++i) {
            const n = value(rows[i], rows[i-1]);
            if (!Number.isFinite(n) || n < 0) continue;
            peak = Math.max(peak, n);
            sum += n;
            points.push([(rows[i].start - origin) / 1000, n]);
        }
        if (points.length) series.push({id, unit, points, peak, mean:sum / points.length});
    }
    // Kernel and user time are in 100 ns units. Report logical cores, independent of CPU count.
    const cores = (r,p) => p && r.start > p.start ? (r.a - p.a + r.b - p.b) / (10 * (r.start - p.start)) : null;
    sample("render", "Render CPU", "cores", cores);
    sample("process", "Process CPU", "cores", cores);
    sample("gpu", "GPU busy", "%", r => r.a / 100);
    sample("decode", "GPU video decode", "%", r => r.a / 100);
    sample("ram", "Memory", "MiB", r => r.a / 1048576);
    sample("vram", "GPU dedicated", "MiB", r => r.a / 1048576);
    return series;
}

// Prefix totals split a span at callback boundaries, including spans crossing many frames.
// Track render-thread time and concurrent worker time separately, even for the same phase.
function phaseTimes(groups, tid, ends, gaps, threshold, late) {
    const prefix = [0], last = ends.length - 1;
    gaps.forEach((ms,i) => prefix.push(prefix[i] + (ms > threshold ? ends[i+1] - ends[i] : 0)));
    function lateTime(t) {
        let lo = 0, hi = last;
        while (lo < hi) {
            const mid = (lo + hi + 1) >>> 1;
            if (ends[mid] <= t) lo = mid;
            else hi = mid - 1;
        }
        return prefix[lo] + (gaps[lo] > threshold ? t - ends[lo] : 0);
    }
    const phases = [];
    for (const [name, rows] of groups) {
        const buckets = [[0,0], [0,0]];
        for (const row of rows) {
            const a = Math.max(row.start, ends[0]), b = Math.min(row.end, ends[last]);
            if (b <= a) continue;
            const slow = lateTime(b) - lateTime(a);
            const bucket = buckets[Number(row.tid !== tid)];
            bucket[0] += b - a - slow;
            bucket[1] += slow;
        }
        buckets.forEach(([normal, slow], worker) => {
            if (!normal && !slow) return;
            const onTime = gaps.length > late ? normal / (gaps.length - late) / 1000 : null;
            const delayed = late ? slow / late / 1000 : null;
            const change = onTime === null || delayed === null ? null : delayed - onTime;
            phases.push({name, worker:!!worker, onTime, delayed, change});
        });
    }
    return phases.sort((a,b) => (b.change ?? b.delayed ?? b.onTime) - (a.change ?? a.delayed ?? a.onTime));
}

const advice = new Map([
    ["Present", "present"], ["Routed presentation", "routing"], ["Frame prep", "prep"],
    ["Character draw", "character"], ["Slow SetRenderTarget", "targets"], ["Audio cursor", "audio"],
    ["Main movie copy", "video"], ["Video accepted", "video"], ["GPU video processing", "video"],
    ["Wait for GPU copy", "video"], ["Video read", "video"], ["Worker transfer", "video"],
    ["Shutter worker transfer", "shutter"], ["Shutter video read", "shutter"]
]);

export function analyzeCapture(text) {
    const {session, groups, dropped, meta} = readCapture(text);
    const ends = (groups.get("Presented") || []).filter(r => r.tid === session.tid).map(r => r.start);
    if (ends.length < 2 || ends.at(-1) <= ends[0]) throw Error("callbacks");
    const hz = session.b, budget = 1000 / hz, threshold = budget * 1.5;
    const gaps = ends.slice(1).map((t,i) => (t - ends[i]) / 1000);
    const sorted = [...gaps].sort((a,b) => a-b);
    const percentile = q => sorted[Math.ceil(q * gaps.length) - 1];
    const late = gaps.filter(ms => ms > threshold).length;
    const phases = phaseTimes(groups, session.tid, ends, gaps, threshold, late);
    const series = resourceSeries(groups, ends[0]);
    const duration = (ends.at(-1) - ends[0]) / 1000;
    // Game frame wraps the whole interval. A worker overlap alone cannot identify a render stall.
    const leads = phases.filter(p => !p.worker && p.name !== "Game frame" && p.change >= Math.max(0.2, budget * .05))
        .slice(0,3).map(p => ({...p, advice:advice.get(p.name) || "repeat"}));
    const pressure = series.filter(s => ["gpu","render","decode"].includes(s.id) && s.points.length >= 3 &&
        s.mean >= (s.id === "render" ? .9 : 90));
    return {hz, budget, threshold, late, gaps, duration, series, dropped, phases, leads, pressure,
            starts:ends.slice(0,-1).map(t => (t - ends[0]) / 1000), rate:1000 * gaps.length / duration,
            output:meta.find(m => m.name === "Output"), p95:percentile(.95), p99:percentile(.99), max:sorted.at(-1)};
}
