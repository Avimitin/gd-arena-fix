import {mountCabinet} from "./cabinet.js";
import {initialLanguage,translate} from "./i18n.js";
import {renderSettings} from "./settings-view.js";
import {createCabinetLabels, renderCabinet, renderHeading, renderStatus} from "./studio-view.js";
import {diagnosticsPanel} from "./diagnostics.js";

const $ = id => document.getElementById(id);
const bridge = window.chrome.webview;
const send = command => bridge.postMessage(command);
const roles = ["main","left","right","touch"];
let locale = initialLanguage();
const t = key => translate(locale,key);
const diagnosis=diagnosticsPanel($("diagnosis"),send,()=>locale,t);
let bindings = [], saved = {}, draft = {}, devices = [], selected = "general", cabinet;
let file = "", overrides = "", conversion = false, busy = false, ready = false;
let noticeKey = "", detail = "", lastDirty = false;
let instrument = localStorage.getItem("studio.instrument") === "guitar" ? "guitar":"drum";
function changed() {return Object.keys(saved).some(id=>saved[id] !== draft[id]);}
function status(){
  const dirty=changed();
  if(dirty !== lastDirty){send(dirty?"dirty":"clean");lastDirty=dirty;}
  renderStatus({dirty, ready, busy, file, noticeKey, conversion, detail}, t);
}
function paint() { renderCabinet({roles, draft, instrument, selected, cabinet}, t); }
function heading() { renderHeading({locale, instrument, cabinet}, t); }
function edit(id, value) {
  const previous = draft[id];
  draft[id] = value;
  if (id === "outputs.enabled" && value === "1" && draft["display.refresh"] === "60" && draft["display.animationtiming"] === "0") {
    Object.assign(draft, {"display.refresh":"120", "display.animationtiming":"2", "display.notesmoothing":"1"});
  }
  if (id.startsWith("output.") && id.endsWith(".mode") && value === "exclusive") {
    const prefix = id.slice(0, -4);
    draft[prefix + "x"] = draft[prefix + "y"] = "0";
  }
  noticeKey = detail = "";
  if (id === "outputs.enabled" || id === "outputs.customrouting") {
    renderPanel();
    $(id)?.focus({preventScroll:true});
  } else if (id.endsWith(".mode") || (id.startsWith("output.") && id.endsWith(".refresh") && (value === "0" || previous === "0"))) renderPanel();
  paint();
  status();
}
function restoreRendering() {
  Object.assign(draft, {"display.width":"3840","display.height":"2160","display.refresh":"60","display.animationtiming":"0",
    "display.notesmoothing":"0","display.diagnostics":"0","display.disablelive2d":"0","display.disablesidecompositing":"0",
    "output.left.renderlive2d":"1","output.right.renderlive2d":"1"});
  noticeKey = detail = "";
  renderPanel(); paint(); status();
}
const settingsActions = {
  edit,
  resolution(value) {
    const [width, height] = value.split("×");
    edit("display.width", width);
    edit("display.height", height);
  },
  desktop(role, enabled) { edit("output." + role + ".refresh", enabled ? "0" : "60"); },
  diagnose: diagnosis.open, restore: restoreRendering,
  inventory: () => send("monitors"), identify: () => send("identify"),
  saveAs: () => save("saveAs"), open: () => send("open"),
  reload() { if (!changed() || confirm(t("discard"))) send("reload"); }
};
function renderPanel() {
  renderSettings({selected, bindings, draft, devices, overrides, conversion}, t, settingsActions);
}
function openPanel(role){
  if(!ready||busy)return;
  selected=role;renderPanel();paint();$("sheet").scrollTop=0;
  ($("tab-"+role)||$("close")).focus({preventScroll:true});
}
function closePanel(){
  const previous=selected;
  openPanel("general");
  $("pick-"+previous)?.focus({preventScroll:true});
}
function save(command){
  if(busy||!ready)return;
  const edits=Object.entries(draft).filter(([id,val])=>saved[id]!==val).map(([id,val])=>id+"="+val);
  busy=true;status();send([command,...edits].join("\n"));
}
bridge.addEventListener("message",({data})=>{
  if(diagnosis.receive(data))return;
  busy=false;detail="";
  if(data.type==="state"){
    ready=true;bindings=data.bindings;saved=data.fields;draft={...saved};devices=data.monitors;file=data.path;overrides=data.overrides;conversion=data.convert;
    noticeKey=data.saved?"saved":"";renderPanel();paint();
  }else if(data.type==="monitors"){devices=data.monitors;renderPanel();}
  else if(data.type==="invalid"){
    const parts=data.field.split(".");
    openPanel(parts[0]==="display" && (parts[1].startsWith("key") || parts[1]==="premiumexit")?"keyboard":parts[0]==="output"?parts[1]:["width","height","refresh","animationtiming","notesmoothing"].includes(parts[1])?"main":"general");
    const control=$(data.field);if(control){const box=control.closest("details");if(box)box.open=true;control.focus();}
    noticeKey=data.detail.includes("separate monitor")?"exclusiveError":data.detail.includes("dimensions")?"pairError":"invalid";
    detail=locale==="en"?data.detail:(control?.closest("label")?.firstChild?.textContent||data.field);
  }else if(data.type==="error"){noticeKey=data.conflict?"conflict":"fileError";detail=data.conflict?"":data.detail;}
  status();
});
const updateLeaders = createCabinetLabels(roles, openPanel);
function drawLeaders() { updateLeaders(cabinet, selected==="keyboard"?"general":selected); }
for(const role of ["general","keyboard"])$("tab-"+role).onclick=()=>openPanel(role);
$("close").onclick=closePanel;
$("save").onclick=()=>save("save");$("reset").onclick=()=>{if(selected!=="general")closePanel();cabinet?.reset();};
$("instrument").onchange=e=>{instrument=e.target.value;localStorage.setItem("studio.instrument",instrument);cabinet?.setInstrument(instrument);paint();};
$("language").onchange=e=>{locale=e.target.value;localStorage.setItem("studio.locale",locale);send("language\n"+locale);heading();renderPanel();paint();detail="";status();};
document.addEventListener("keydown",e=>{
  if($("diagnosis").open)return;
  if(e.key==="Escape"&&selected!=="general")closePanel();
  if(e.ctrlKey&&e.key.toLowerCase()==="s"){e.preventDefault();save("save");}
});
try{cabinet=mountCabinet($("scene"),{onSelect:openPanel,onViewChange:drawLeaders});cabinet.setInstrument(instrument);}
catch{ $("shortcuts").classList.add("flat");$("reset").hidden=true; }
heading();paint();status();send("language\n"+locale);send("load");
