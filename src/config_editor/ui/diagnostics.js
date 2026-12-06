import {buildDiagnosticReport} from "./diagnostic-report.js";
import {diagnosticText} from "./diagnostics-i18n.js";
import {createDiagnosticsView} from "./diagnostics-view.js";

export function diagnosticsPanel(dialog, send, locale, label) {
  let pending = false, lines = [];
  const text = (key, values) => diagnosticText(locale(), key, values);
  const view = createDiagnosticsView(dialog, {
    choose: () => check("chooseLog"),
    rerun: () => check("diagnose"),
    async copy() {
      try {
        await navigator.clipboard.writeText(lines.map(line => line.value).join("\n"));
        view.copyLabel(text("copied"));
      } catch {
        view.selectReport();
      }
    }
  });
  function check(command) {
    if (pending) return;
    pending = true;
    view.setBusy(true);
    view.copyLabel(text("copy"));
    view.checking(text("check"));
    send(command);
  }
  return {
    open() {
      view.open(label("diagnose"), label("close"), text);
      check("diagnose");
    },
    receive(data) {
      if (data.type !== "diagnosis" && data.type !== "diagnoseCancelled") return false;
      if (data.type === "diagnosis") lines = buildDiagnosticReport(data.facts, text, label);
      pending = false;
      view.setBusy(false);
      view.render(lines);
      return true;
    }
  };
}
