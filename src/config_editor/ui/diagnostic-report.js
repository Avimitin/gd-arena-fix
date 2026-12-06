// The same ordered readings feed the on-screen report and the clipboard.
export function buildDiagnosticReport(facts, text, label) {
  const lines = [];
  const add = (kind, value) => lines.push({kind, value});
  const reading = (key, value) => add("reading", text(key) + " · " + value);
  const finding = (key, rate) => add("finding", text(key, {rate}));
  // Fractional display modes and sampling jitter can put a reading just under its nominal rate.
  const below = (value, reference) => Number(reference) > 0 && Number(value) < Number(reference) * 0.99;
  if (facts.failed) {
    finding("failed");
    return lines;
  }

  add("heading", text("sample"));
  if (facts.callback !== undefined && Number(facts.frames) > 0) {
    const fps = Number(facts.callback) * Number(facts.ready) / Number(facts.frames);
    reading("estimate", fps.toFixed(2) + " FPS");
    reading("cadence", facts.callback + " Hz");
    reading("ready", facts.ready + " / " + facts.frames);
    add("reading", text("sampleScope"));
    const logged = Number(facts.requested) > 0;
    const reference = logged ? facts.requested : facts.target;
    if (below(fps, reference)) finding(logged ? "belowLogged" : "belowSaved", reference);
  } else {
    finding(facts.stopped ? "stopped" : facts.olderRun ? "older" : "none");
  }
  if (facts.requested) reading("actual", facts.requested + " Hz");
  const source = facts.fromSpice ? "spice" : "plugin";
  add("source", facts[source + "File"] ? facts[source + "File"] + " · " + facts[source + "Date"] : "gd-arena-fix.log · " + text("missing"));

  add("heading", text("config"));
  reading("desktop", facts.desktops || text("unknown"));
  if (facts.enabled === undefined) {
    finding("missingIni");
  } else {
    reading("timing", Number(facts.target) > 0 ? facts.target + " Hz" : text("unknown"));
    if (facts.enabled !== "1") finding("off");
    for (const role of ["main", "left", "right", "touch"]) {
      const prefix = "route." + role + ".";
      const device = facts[prefix + "device"];
      if (!device) continue;
      const exclusive = facts[prefix + "mode"] === "exclusive";
      const desktopRate = !exclusive || facts[prefix + "hz"] === "0";
      const rate = facts[prefix + (desktopRate ? "desktop" : "hz")];
      const mode = label(exclusive ? "exclusive" : "borderless");
      const description = desktopRate ? text("desktopRate") : "";
      reading("mode", [label(role), device, mode, description, rate ? rate + " Hz" : text("unknown")].filter(Boolean).join(" · "));
      if (!facts[prefix + "connected"]) {
        finding("unresolved");
        continue;
      }
      if (facts[prefix + "fallback"]) add("finding", text("fallback", {device: facts[prefix + "fallback"]}));
      const display = device.match(/DISPLAY(\d+)$/i)?.[1];
      if (facts["exclusive." + display]) reading("routed", facts["exclusive." + display]);
      if (facts.enabled === "1" && Number(rate) > 0 && below(rate, facts.target))
        finding(desktopRate ? "desktopFix" : "routeFix", facts.target);
    }
  }

  add("heading", "spice2x");
  if (facts.spiceFile) {
    add("source", facts.spiceFile + " · " + facts.spiceDate);
    reading("layout", facts.layout || text("unknown"));
    reading("dll", text(facts.loaded ? "yes" : "absent"));
    if (facts.layout && facts.layout !== "four-window" && facts.enabled === "1") finding("layoutFix");
    if (Number(facts.forced) > 0) {
      reading("force", facts.forced + " Hz");
      if (below(facts.forced, facts.requested)) finding("forceFix", facts.requested);
    }
    if (facts.spiceMode) reading("sourceMode", facts.spiceMode + " Hz");
    if (facts.windowed || facts.singleAdapter) {
      reading("flags", [facts.windowed && "-w", facts.singleAdapter && "-graphics-force-single-adapter"].filter(Boolean).join(" "));
      if (facts.enabled === "1" && Object.entries(facts).some(([key, value]) => key.endsWith(".mode") && value === "exclusive"))
        finding("flagsFix");
    }
    if (facts.driverRequest) add("reading", text("driverRequest"));
  } else {
    add("source", "log.txt · " + text("missing"));
  }

  add("heading", text("nv"));
  if (facts.nvScope) add("source", facts.nvScope === "global" ? text("global") : facts.nvScope);
  reading("cap", facts.cap === undefined ? text("unknown") : facts.cap === "0" ? text("unlimited") : facts.cap + " FPS");
  if (Number(facts.cap) > 0 && below(facts.cap, facts.target)) finding("capFix", facts.target);
  reading("sync", facts.vsync?.startsWith("1/") ? facts.vsync : text(facts.vsync === "off" ? "disabled" : facts.vsync || "unknown"));
  if (facts.vsync?.startsWith("1/")) finding("interval");
  return lines;
}
