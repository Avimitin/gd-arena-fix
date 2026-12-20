import {profileText} from "./profile-text.js";

function node(tag, value, cls) {
    const el = document.createElement(tag);
    if (value !== undefined) el.textContent = value;
    if (cls) el.className = cls;
    return el;
}
const ms = n => n.toFixed(2) + " ms";
const seconds = n => (n / 1000).toFixed(2) + " s";
const signed = n => (n > 0 ? "+" : "") + n.toFixed(2);

function metrics(report, t) {
    const row = node("div", undefined, "pr-stats");
    for (const [title, value] of [[t("rate"),report.rate.toFixed(1)], ["P95",ms(report.p95)],
        ["P99",ms(report.p99)], [t("late"),report.late + " / " + report.gaps.length]]) {
        const cell = node("div");
        cell.append(node("small",title),node("strong",value));
        row.append(cell);
    }
    return row;
}

function timeline(r, t) {
    const box = node("section", undefined, "pr-timing"), head = node("div", undefined, "pr-line");
    const output = node("output"), worst = node("button",t("worst") + " " + ms(r.max));
    head.append(node("h3",t("timeline")),output,worst);
    const graph = node("div", undefined, "pr-plot"), chart = node("canvas"), cursor = node("i");
    const w = chart.width = 1440, h = chart.height = 200;
    const ctx = chart.getContext("2d"), scale = (h-6) / Math.max(r.max, r.threshold * 1.15);
    // Draw only the tallest spike per time bin so a late callback stays visible at high refresh rates.
    const bins = new Int32Array(w / 3).fill(-1);
    for (let i = 0; i < r.gaps.length; ++i) {
        const bin = Math.min(bins.length-1, Math.floor(r.starts[i] / r.duration * bins.length));
        if (bins[bin] < 0 || r.gaps[i] > r.gaps[bins[bin]]) bins[bin] = i;
    }
    bins.forEach((index,x) => {
        if (index < 0) return;
        const n = r.gaps[index];
        ctx.fillStyle = n > r.threshold ? "#c23d20" : "#287cb9";
        ctx.fillRect(x*3, h, 3, -n * scale);
    });
    ctx.setLineDash([9,6]);
    for (const [value,color] of [[r.budget,"#183e65"],[r.threshold,"#c23d20"]]) {
        ctx.beginPath();
        ctx.strokeStyle = color;
        ctx.lineWidth = 2;
        ctx.moveTo(0,h-value*scale);
        ctx.lineTo(w,h-value*scale);
        ctx.stroke();
    }
    graph.tabIndex = 0;
    graph.setAttribute("role","slider");
    graph.setAttribute("aria-label",t("timeline"));
    graph.setAttribute("aria-valuemin",1);
    graph.setAttribute("aria-valuemax",r.gaps.length);
    let index = 0;
    function inspect(i) {
        index = Math.max(0,Math.min(r.gaps.length-1,i));
        cursor.style.left = (100 * r.starts[index] / r.duration) + "%";
        output.textContent = seconds(r.starts[index]) + "  ·  " + ms(r.gaps[index]);
        output.classList.toggle("pr-warn",r.gaps[index] > r.threshold);
        graph.setAttribute("aria-valuenow",index+1);
        graph.setAttribute("aria-valuetext",output.textContent);
    }
    graph.onpointermove = graph.onpointerdown = e => {
        const rect = graph.getBoundingClientRect();
        const x = Math.min(bins.length-1,Math.max(0,Math.floor((e.clientX-rect.left)/rect.width*bins.length)));
        if (bins[x] >= 0) inspect(bins[x]);
    };
    graph.onkeydown = e => {
        const next = {ArrowLeft:index-1,ArrowRight:index+1,ArrowDown:index-1,ArrowUp:index+1,
                      Home:0,End:r.gaps.length-1}[e.key];
        if (typeof next === "number") {
            e.preventDefault();
            inspect(next);
        }
    };
    worst.onclick = () => inspect(r.gaps.indexOf(r.max));
    worst.onclick();
    graph.append(chart,cursor);
    const axis = node("div",undefined,"pr-line pr-axis");
    axis.append(node("span","0 s"), node("span",t("budget")+" "+ms(r.budget)),
                node("span",t("late")+" > "+ms(r.threshold),"pr-warn"),node("span",seconds(r.duration)));
    box.append(head,graph,axis,node("small",t("inspect")));
    return box;
}

function comparisons(r,t) {
    const details = node("details"), table = node("table"), head = table.createTHead().insertRow();
    for (const key of ["phase","normal","slow","diff"]) head.append(node("th",t(key)));
    const body = table.createTBody();
    for (const p of r.phases) {
        const row = body.insertRow();
        row.insertCell().textContent = p.name + (p.worker ? " · " + t("worker") : "");
        row.insertCell().textContent = p.onTime?.toFixed(2) ?? "—";
        row.insertCell().textContent = p.delayed?.toFixed(2) ?? "—";
        row.insertCell().textContent = p.change === null ? "—" : signed(p.change);
    }
    details.append(node("summary",t("phases")),table,node("small",t("overlap")));
    return details;
}

function findings(r,t) {
    const box = node("section",undefined,"pr-findings");
    box.append(node("h3",t("leads")));
    if (!r.leads.length) {
        const msg = !r.late ? "clear" : r.late === r.gaps.length ? "allLate" : "unknown";
        box.append(node("div",t(msg)));
    }
    for (const [rank,p] of r.leads.entries()) {
        const item = node("div",undefined,"pr-lead");
        item.append(node("strong",(rank+1)+". "+p.name),node("span",signed(p.change)+" ms "+t("delta"),"pr-warn"),
                    node("div",t(p.advice)));
        box.append(item);
    }
    for (const s of r.pressure) {
        const tip = {render:"cpuTip",gpu:"targets",decode:"video"}[s.id];
        box.append(node("div",t(s.id)+" · "+t("busy")+" ("+format(s,s.mean,t)+"). "+t(tip)));
    }
    if (r.late || r.pressure.length) box.append(node("small",t("caution")));
    if (r.phases.length) box.append(comparisons(r,t));
    return box;
}

function format(s,n,t) {
    const unit = s.unit === "cores" ? t("cores") : s.unit;
    return n.toFixed(s.unit === "cores" ? 2 : 1) + (unit === "%" ? "" : " ") + unit;
}
function resources(r,t) {
    const box = node("section"), grid = node("div",undefined,"pr-samples");
    for (const id of ["render","process","gpu","decode","ram","vram"]) {
        const s = r.series.find(v => v.id === id);
        const item = node("div");
        item.append(node("strong",t(id)));
        grid.append(item);
        if (!s) {
            item.append(node("small",t("unavailable")));
            continue;
        }
        const chart = node("canvas"), w = chart.width = 560, h = chart.height = 76;
        const ctx = chart.getContext("2d");
        const scale = (h-10) / Math.max(s.peak, s.unit === "%" ? 100 : 1);
        ctx.strokeStyle = ctx.fillStyle = ["gpu","decode","vram"].includes(id) ? "#087971" : "#2767ac";
        ctx.lineWidth = 3;
        ctx.beginPath();
        for (const [time,value] of s.points) {
            const x = 4 + Math.min(1,Math.max(0,time/r.duration))*(w-8), y = h-5-value*scale;
            ctx.lineTo(x,y);
            ctx.fillRect(x-3,y-3,6,6);
        }
        ctx.stroke();
        item.append(chart,node("small",t("mean")+" "+format(s,s.mean,t)+" · "+t("peak")+" "+format(s,s.peak,t)));
    }
    box.append(node("h3",t("resources")),grid,node("small",t("sampled")));
    return box;
}

export async function openProfile(name, locale, refresh) {
    const t = profileText(locale), dialog = node("dialog"), header = node("header"), body = node("div",t("loading"),"pr-body");
    dialog.id = "profile-report";
    dialog.setAttribute("aria-labelledby","pr-title");
    const title = node("h2",t("title")), info = node("small",name), done = node("button",t("close"),"primary");
    title.id = "pr-title";
    done.onclick = () => dialog.close();
    header.append(title,info,done);
    body.setAttribute("role","status");
    dialog.append(header,body);
    document.body.append(dialog);
    const controller = new AbortController();
    let worker;
    dialog.onclose = () => {
        controller.abort();
        worker?.terminate();
        dialog.remove();
        refresh();
    };
    dialog.showModal();
    function failed() {
        worker?.terminate();
        body.replaceChildren(node("div",t("error"),"pr-warn"));
    }
    try {
        const response = await fetch("/__profile/"+encodeURIComponent(name),{signal:controller.signal});
        if (!response.ok) return failed();
        const data = await response.arrayBuffer();
        if (!dialog.open) return;
        worker = new Worker(new URL("./profile-worker.js",import.meta.url), {type:"module"});
        worker.onerror = failed;
        worker.onmessage = ({data:r}) => {
            worker.terminate();
            if (!r) return failed();
            info.textContent = [name, r.output && r.output.a+"×"+r.output.b, r.hz+" Hz"].filter(Boolean).join(" · ");
            body.replaceChildren();
            body.removeAttribute("role");
            if (r.dropped) body.append(node("div",r.dropped+" · "+t("dropped"),"pr-warn"));
            body.append(metrics(r,t),timeline(r,t),findings(r,t),resources(r,t));
        };
        worker.postMessage(data,[data]);
    } catch {
        if (dialog.open) failed();
    }
}
