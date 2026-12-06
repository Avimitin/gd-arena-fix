export function createDiagnosticsView(dialog, actions) {
  const get = id => dialog.querySelector("#" + id);
  const body = get("report"), choose = get("choose-log"), rerun = get("rerun");
  const copy = get("copy-report"), close = get("dismiss-diagnosis");
  choose.onclick = actions.choose;
  rerun.onclick = actions.rerun;
  copy.onclick = actions.copy;
  close.onclick = () => dialog.close();
  const tags = {heading: "h3", reading: "p", finding: "strong", source: "small"};
  return {
    open(title, closeLabel, text) {
      get("diagnosis-title").textContent = title;
      close.setAttribute("aria-label", closeLabel);
      choose.textContent = text("choose");
      rerun.textContent = text("rerun");
      copy.textContent = text("copy");
      dialog.showModal();
    },
    setBusy(busy) {
      choose.disabled = rerun.disabled = copy.disabled = busy;
    },
    checking(message) { body.textContent = message; },
    render(lines) {
      body.replaceChildren(...lines.map(({kind, value}) => {
        const node = document.createElement(tags[kind]);
        node.textContent = value;
        return node;
      }));
      dialog.scrollTop = 0;
    },
    copyLabel(value) { copy.textContent = value; },
    selectReport() {
      const range = document.createRange();
      range.selectNodeContents(body);
      const selection = getSelection();
      selection.removeAllRanges();
      selection.addRange(range);
    }
  };
}
