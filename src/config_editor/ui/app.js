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
const portrait=characterPreview(send,edit,t,editGroup);
const diagnosis=diagnosticsPanel($("diagnosis"),send,()=>locale,t);
let bindings = [], saved = {}, draft = {}, devices = [], selected = "general", cabinet;
let file = "", overrides = "", conversion = false, busy = false, ready = false;
let noticeKey = "", detail = "", lastDirty = false;
let running = false, previews = 0;
const past=[], future=[];
let grouping=false, lastInput=null;
// Treat typing, a slider adjustment or a portrait drag as one edit.
function checkpoint(gesture){
  if(grouping)return;
  const input=document.activeElement;
  const source=gesture??(input.matches('input[type=text],input[type=number],input[type=range]')?input:null);
  if(!source||lastInput!==source){
    past.push({...draft});
    if(past.length>100)past.shift();
  }
  lastInput=source;
  future.length=0;
}
function editGroup(apply){
  checkpoint();
  grouping=true;
  try{apply();}finally{grouping=false;}
}
function stepHistory(from,to){
  if(!from.length||busy)return;
  const focus=document.activeElement.id;
  lastInput=null;
  to.push(draft);
  draft=from.pop();
  noticeKey=detail="";
  renderPanel();paint();status();
  $(focus)?.focus({preventScroll:true});
}
document.addEventListener("focusout",()=>{lastInput=null;});
document.addEventListener("pointerdown",()=>{lastInput=null;},true);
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
  $("undo").disabled=busy||!past.length;
  $("redo").disabled=busy||!future.length;
  const launchLabel=t(running?"gameRunning":dirty||conversion?"saveStart":"startGame");
  $("start-game").querySelector("span").textContent=launchLabel;
  $("launch-confirm").textContent=launchLabel;
  $("start-game").disabled=!ready||busy||running;
  $("launch-options").title=outputMode().help;
  $("launch-options").disabled=$("instrument").disabled=!ready||busy;
}
function paint() {
  portrait.render(selected==="characters",draft);
  if(selected!=="characters")renderCabinet({roles, draft, instrument, selected, cabinet}, t);
}
function heading() { renderHeading({locale, instrument, cabinet}, t); }
function edit(id, value, gesture) {
  const previous = draft[id];
  if(previous===value)return;
  checkpoint(gesture);
  draft[id] = value;
  if (id === "outputs.enabled" && value === "1" && draft["display.refresh"] === "60" && draft["display.animationtiming"] === "0") {
    Object.assign(draft, {"display.refresh":"120", "display.animationtiming":"2", "display.notesmoothing":"1"});
  }
  if (id.startsWith("output.") && id.endsWith(".mode") && value === "exclusive") {
    const prefix = id.slice(0, -4);
    draft[prefix + "x"] = draft[prefix + "y"] = "0";
  }
  noticeKey = detail = "";
  if (id === "outputs.enabled" || id === "outputs.customrouting" || id.endsWith(".mode") ||
      (id.startsWith("output.") && id.endsWith(".refresh") && (value === "0" || previous === "0"))) {
    const focus=document.activeElement.id;
    renderPanel();
    $(focus)?.focus({preventScroll:true});
  }
  paint();
  status();
}
function restoreRendering() {
  checkpoint();
  Object.assign(draft, {"display.width":"3840","display.height":"2160","display.refresh":"60","display.animationtiming":"0",
    "display.notesmoothing":"0","display.diagnostics":"0","display.disablelive2d":"0","display.disablesidecompositing":"0",
    "output.left.renderlive2d":"1","output.right.renderlive2d":"1"});
  noticeKey = detail = "";
  renderPanel(); paint(); status();
}
const settingsActions = {
  edit, editGroup,
  selectCharacter:portrait.select,
  chooseCharacter: id => send("chooseCharacter\n"+id),
  chooseBackground: id => send("chooseBackground\n"+id),
  resolution(value) {
    const [width, height] = value.split("×");
    editGroup(()=>{
      edit("display.width", width);
      edit("display.height", height);
    });
  },
  desktop(role, enabled) { edit("output." + role + ".refresh", enabled ? "0" : "60"); },
  diagnose: diagnosis.open, restore: restoreRendering,
  inventory: () => send("monitors"), identify: () => send("identify")
};
function renderPanel() {
  renderSettings({selected, bindings, draft, devices, overrides, conversion}, t, settingsActions);
}
function openPanel(role){
  if(!ready||busy)return;
  selected=role;renderPanel();paint();$("fields").scrollTop=0;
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
  $("command-label").textContent=t("launchBase")+":";
  $("launch-command").textContent=data.command;
  $("extra-label").textContent=t("launchExtra")+":";
  $("launch-note").textContent=t("launchNote");
  $("launch-error").textContent=data.error?[t(data.error),data.detail].filter(Boolean).join(" "):"";
  $("launch-done").textContent=t("launchDone");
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
    past.length=future.length=0;
    lastInput=null;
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
    const control=$(data.field);
    const level=control?.closest("[data-level]")?.dataset.level;
    if(level){
      const selector=$("background-difficulty");
      selector.value=level;selector.onchange();
    }
    if(control){const box=control.closest("details");if(box)box.open=true;control.focus();}
    noticeKey=data.detail.includes("separate monitor")?"exclusiveError":data.detail.includes("dimensions")?"pairError":"invalid";
    detail=parts[0]==="backgrounds"?t("invalidBackground"):parts[0]==="characters"?t("invalidModel"):locale==="en"?data.detail:(control?.closest("label")?.firstChild?.textContent||data.field);
  }else if(data.type==="error"){noticeKey=data.conflict?"conflict":"fileError";detail=data.conflict?"":data.detail;}
  status();
});
const updateLeaders = createCabinetLabels(roles, openPanel);
function drawLeaders() { updateLeaders(cabinet, roles.includes(selected)?selected:"general"); }
for(const role of ["general","keyboard","characters"])$("tab-"+role).onclick=()=>openPanel(role);
$("close").onclick=closePanel;
for(const [id,direction] of [["previous-output",-1],["next-output",1]]){
  $(id).onclick=()=>{
    openPanel(roles[(roles.indexOf(selected)+direction+roles.length)%roles.length]);
    $(id).focus();
  };
}
$("undo").onclick=()=>stepHistory(past,future);
$("redo").onclick=()=>stepHistory(future,past);
$("open").onclick=()=>send("open");
$("saveAs").onclick=()=>save("saveAs");
function reload(){
  busy=true;status();send("reload");
}
$("reload").onclick=()=>changed()?$("discard").showModal():reload();
$("discard-confirm").onclick=()=>{$("discard").close();reload();};
$("cancel").onclick=()=>$("discard").close();
$("launch-options").onclick=()=>{
  showLaunch({command:"…"});
  $("launch-confirm").disabled=true;
  request("preview");
};
$("launch-done").onclick=()=>launchDialog.close();
$("start-game").onclick=$("launch-confirm").onclick=()=>{
  if(launchDialog.open)launchDialog.close();
  save("start");
};
extra.oninput=()=>{
  edit("launcher.extraflags",extra.value);
  $("launch-confirm").disabled=true;
  request("preview");
};
$("save").onclick=()=>save("save");
$("reset").onclick=()=>cabinet?.reset();
$("instrument").onchange=e=>{instrument=e.target.value;localStorage.setItem("studio.instrument",instrument);cabinet?.setInstrument(instrument);paint();};
$("language").onchange=e=>{locale=e.target.value;localStorage.setItem("studio.locale",locale);send("language\n"+locale);heading();renderPanel();paint();detail="";status();};
for(const group of [$("studio-tabs"),$("slot-tabs")]){
  group.onkeydown=e=>{
    if(!["ArrowLeft","ArrowRight","Home","End"].includes(e.key))return;
    e.preventDefault();
    const buttons=[...group.children],n=buttons.length;
    const i=buttons.indexOf(e.target);
    const next=e.key==="Home"?0:e.key==="End"?n-1:(i+n+(e.key==="ArrowLeft"?-1:1))%n;
    buttons[next].focus();buttons[next].click();
  };
}
document.addEventListener("keydown",e=>{
  if(e.isComposing||e.altKey)return;
  const dialog=document.querySelector("dialog[open]");
  if(dialog){
    if(e.metaKey&&e.key==="."){e.preventDefault();dialog.close();}
    return;
  }
  if(e.key==="Escape"&&selected!=="general")closePanel();
  if(!e.ctrlKey&&!e.metaKey)return;
  const key=e.key.toLowerCase();
  if(key==="s"){e.preventDefault();save(e.shiftKey?"saveAs":"save");}
  if(key==="z"||key==="y"){
    e.preventDefault();
    $(key==="y"||e.shiftKey?"redo":"undo").click();
  }
});
try{cabinet=mountCabinet($("scene"),{onSelect:openPanel,onViewChange:drawLeaders});cabinet.setInstrument(instrument);}
catch{ $("shortcuts").classList.add("flat");$("reset").hidden=true; }
heading();paint();status();send("language\n"+locale);send("load");
