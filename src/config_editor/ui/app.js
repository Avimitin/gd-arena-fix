import {mountCabinet} from "./cabinet.js";
import {characterPreview} from "./character-preview.js";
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
const portrait=characterPreview(send,edit,t);
const diagnosis=diagnosticsPanel($("diagnosis"),send,()=>locale,t);
let bindings = [], saved = {}, draft = {}, devices = [], selected = "general", cabinet;
let file = "", overrides = "", conversion = false, busy = false, ready = false;
let noticeKey = "", detail = "", lastDirty = false;
let running = false, previews = 0;
function outputMode(){
  const plugin=draft["outputs.enabled"]==="1";
  const routed=plugin&&draft["outputs.customrouting"]==="1";
  return {label:t(routed?"launchRouted":"launchSingle"),
    help:t(routed?"launchRoutes":plugin?"launchOverlay":"launchVanilla")};
}
const launchDialog=$("launcher"), extra=$("launcher.extraflags");
let instrument = localStorage.getItem("studio.instrument") === "guitar" ? "guitar":"drum";
function changed() {return Object.keys(saved).some(id=>saved[id] !== draft[id]);}
function status(){
  const dirty=changed();
  if(dirty !== lastDirty){send(dirty?"dirty":"clean");lastDirty=dirty;}
  renderStatus({dirty, ready, busy, file, noticeKey, conversion, detail}, t);
  $("start-game").textContent=$("launch-confirm").textContent=t(running?"gameRunning":dirty||conversion?"saveStart":"startGame");
  $("start-game").disabled=!ready||busy||running;
  const mode=outputMode();
  $("launch-options").textContent=t("launchOptions")+" · "+mode.label;
  $("launch-options").title=mode.help;
  $("launch-options").disabled=$("instrument").disabled=!ready||busy;
}
function paint() {
  portrait.render(selected==="characters",draft);
  if(selected!=="characters")renderCabinet({roles, draft, instrument, selected, cabinet}, t);
}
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
  selectCharacter:portrait.select,
  chooseCharacter: id => send("chooseCharacter\n"+id),
  chooseBackground: id => send("chooseBackground\n"+id),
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
function request(command){
  if(command==="preview")previews++;
  const edits=Object.entries(draft).filter(([id,val])=>saved[id]!==val).map(([id,val])=>id+"="+val);
  const args=command==="start"||command==="preview"?[command,instrument]:[command];
  send([...args,...edits].join("\n"));
}
function save(command){
  if(busy||!ready)return;
  busy=true;status();request(command);
}
function showLaunch(data){
  const mode=outputMode();
  $("launch-title").textContent=t("launchOptions");
  $("launch-mode").textContent=$("instrument").selectedOptions[0].text+" · "+mode.label;
  $("launch-help").textContent=mode.help;
  $("command-label").textContent=t("launchBase");
  $("launch-command").textContent=data.command;
  $("extra-label").textContent=t("launchExtra");
  $("launch-note").textContent=t("launchNote");
  $("launch-error").textContent=data.error?[t(data.error),data.detail].filter(Boolean).join(" "):"";
  $("launch-done").textContent=t("launchDone");
  $("dismiss-launch").setAttribute("aria-label",t("close"));
  $("launch-confirm").disabled=running||!!data.error;
  if(!launchDialog.open){
    extra.value=draft["launcher.extraflags"];
    launchDialog.showModal();
    extra.focus();
  }
}
bridge.addEventListener("message",({data})=>{
  if(portrait.receive(data))return;
  if(diagnosis.receive(data))return;
  if(data.type==="preview"){
    if(--previews===0&&launchDialog.open)showLaunch(data);
    return;
  }
  if(data.type==="gameExit"){
    running=false;
    noticeKey=data.code?"gameExitError":"";
    detail=data.code?String(data.code):"";
    if(launchDialog.open)request("preview");
    status();return;
  }
  busy=false;detail="";
  if(data.type==="launch"){
    if(data.error)showLaunch(data);
    else {running=true;noticeKey="gameRunning";}
  }else if(data.type==="state"){
    ready=true;bindings=data.bindings;saved=data.fields;draft={...saved};devices=data.monitors;file=data.path;overrides=data.overrides;conversion=data.convert;
    noticeKey=data.saved?"saved":"";renderPanel();paint();
  }else if(data.type==="background"){
    edit(data.field,data.path);renderPanel();$(data.field)?.focus();
  }else if(data.type==="character"){
    portrait.select(data.field);edit(data.field,data.path);renderPanel();paint();$(data.field)?.focus();
  }else if(data.type==="monitors"){devices=data.monitors;renderPanel();}
  else if(data.type==="invalid"){
    const parts=data.field.split(".");
    openPanel(parts[0]==="characters"?"characters":parts[0]==="display" && (parts[1].startsWith("key") || parts[1]==="premiumexit")?"keyboard":parts[0]==="output"?parts[1]:["width","height","refresh","animationtiming","notesmoothing"].includes(parts[1])?"main":"general");
    const control=$(data.field);if(control){const box=control.closest("details");if(box)box.open=true;control.focus();}
    noticeKey=data.detail.includes("separate monitor")?"exclusiveError":data.detail.includes("dimensions")?"pairError":"invalid";
    detail=parts[0]==="backgrounds"?t("invalidBackground"):parts[0]==="characters"?t("invalidModel"):locale==="en"?data.detail:(control?.closest("label")?.firstChild?.textContent||data.field);
  }else if(data.type==="error"){noticeKey=data.conflict?"conflict":"fileError";detail=data.conflict?"":data.detail;}
  status();
  if(data.type==="error"||data.type==="invalid")$("notice").scrollIntoView({block:"nearest"});
});
const updateLeaders = createCabinetLabels(roles, openPanel);
function drawLeaders() { updateLeaders(cabinet, roles.includes(selected)?selected:"general"); }
for(const role of ["general","keyboard","characters"])$("tab-"+role).onclick=()=>openPanel(role);
$("close").onclick=closePanel;
$("launch-options").onclick=()=>{
  showLaunch({command:"…"});
  $("launch-confirm").disabled=true;
  request("preview");
};
$("dismiss-launch").onclick=$("launch-done").onclick=()=>launchDialog.close();
$("start-game").onclick=$("launch-confirm").onclick=()=>{
  if(launchDialog.open)launchDialog.close();
  save("start");
};
extra.oninput=()=>{
  edit("launcher.extraflags",extra.value);
  $("launch-confirm").disabled=true;
  request("preview");
};
$("save").onclick=()=>save("save");$("reset").onclick=()=>{if(selected!=="general")closePanel();cabinet?.reset();};
$("instrument").onchange=e=>{instrument=e.target.value;localStorage.setItem("studio.instrument",instrument);cabinet?.setInstrument(instrument);paint();};
$("language").onchange=e=>{locale=e.target.value;localStorage.setItem("studio.locale",locale);send("language\n"+locale);heading();renderPanel();paint();detail="";status();};
document.addEventListener("keydown",e=>{
  if($("diagnosis").open||launchDialog.open)return;
  if(e.key==="Escape"&&selected!=="general")closePanel();
  if(e.ctrlKey&&e.key.toLowerCase()==="s"){e.preventDefault();save("save");}
});
try{cabinet=mountCabinet($("scene"),{onSelect:openPanel,onViewChange:drawLeaders});cabinet.setInstrument(instrument);}
catch{ $("shortcuts").classList.add("flat");$("reset").hidden=true; }
heading();paint();status();send("language\n"+locale);send("load");
