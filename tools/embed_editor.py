"""Generate the WebView2 resource table for the standalone Windows editor."""
from pathlib import Path
import sys

root, out, sdk, nvapi, purism, libwebp = map(Path, sys.argv[1:])
ui = root / "src/config_editor/ui"
assets = {p.relative_to(ui).as_posix(): p for p in ui.rglob("*") if p.is_file()}
assets["nvapi-license.txt"] = nvapi / "License.txt"
assets["purism-license.txt"] = purism / "LICENSE"
assets["libwebp-license.txt"] = libwebp / "COPYING"
assets["libwebp-patents.txt"] = libwebp / "PATENTS"
for name in ("LICENSE.txt", "NOTICE.txt"):
    assets["webview2-" + name] = sdk / name
types = {".js": "text/javascript", ".html": "text/html", ".css": "text/css",
         ".webp": "image/webp", ".png": "image/png", ".ico": "image/x-icon", ".txt": "text/plain"}
out.mkdir(parents=True, exist_ok=True)
resources, table = [], []
for i, (url, path) in enumerate(sorted(assets.items()), 300):
    resources.append(f'{i} RCDATA "{path.as_posix()}"')
    table.append(f'{{L"/{url}", {i}, L"{types[Path(url).suffix]}"}},')
(out / "studio.rc").write_text("#pragma code_page(65001)\n"+"\n".join(resources)+"\n", encoding="utf-8")
(out / "studio_assets.inc").write_text("\n".join(table)+"\n", encoding="ascii")
