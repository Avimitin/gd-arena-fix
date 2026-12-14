import {mountCabinet} from "./cabinet.js";
import {characterPreview} from "./character-preview.js";
import {initialLanguage,translate} from "./i18n.js";
import {renderSettings, studioTabs, fieldPanel} from "./settings-view.js";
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
let noticeKey = "", detail = "";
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
  request("draft");
}
function stepHistory(from,to){
  if(!from.length||busy)return;
  const focus=document.activeElement.id;
  lastInput=null;
  to.push(draft);
  draft=from.pop();
  noticeKey=detail="";
  renderPanel();paint();status();request("draft");
  $(focus)?.focus({preventScroll:true});
}
document.addEventListener("focusout",()=>{lastInput=null;});
document.addEventListener("pointerdown",()=>{lastInput=null;},true);
const launchDialog=$("launcher"), extra=$("launcher.extraflags");
let instrument = localStorage.getItem("studio.instrument") === "guitar" ? "guitar":"drum";
function changed() {return Object.keys(saved).some(id=>saved[id] !== draft[id]);}
function status(){
  const dirty=changed();
  renderStatus({dirty, ready, busy, file, noticeKey, conversion, detail}, t);
  $("undo").disabled=busy||!past.length;
  $("redo").disabled=busy||!future.length;
  const autoplay=draft["display.autoplay"]==="1";
  const launchLabel=t(running?"gameRunning":dirty||conversion?
    (autoplay?"saveAutoplay":"saveStart"):(autoplay?"startAutoplay":"startGame"));
  $("start-game").classList.toggle("autoplay",autoplay);
  $("start-game").title=autoplay?t("autoPlayHelp"):"";
  const caption=$("start-game").querySelector("span");
  if(caption.textContent!==launchLabel)caption.textContent=$("launch-confirm").textContent=launchLabel;
  $("start-game").disabled=!ready||busy||running;
  $("launch-options").title=t("automaticLayout");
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
  if (id.startsWith("output.") && id.endsWith(".mode") && value === "exclusive") {
    const prefix = id.slice(0, -4);
    draft[prefix + "x"] = draft[prefix + "y"] = "0";
  }
  noticeKey = detail = "";
  if (id==="output.left.enabled" || id.endsWith(".mode") || id.endsWith(".monitor") ||
      (id.startsWith("output.") && id.endsWith(".refresh"))) {
    const focus=document.activeElement.id;
    renderPanel();
    $(focus)?.focus({preventScroll:true});
  }
  // Text, timing and binding edits do not change the cabinet artwork.
  if(selected==="characters" || (id.startsWith("output.") && (id.endsWith(".enabled") || id.endsWith(".renderlive2d"))))
    paint();
  status();
  if(!grouping)request("draft");
}
function restoreRendering() {
  checkpoint();
  Object.assign(draft, {"display.width":"3840","display.height":"2160","display.refresh":"60","display.animationtiming":"0",
    "display.notesmoothing":"0","display.diagnostics":"0","display.disablelive2d":"0","display.disablesidecompositing":"0",
    "output.left.renderlive2d":"1","output.right.renderlive2d":"1","outputs.forceresultlive2d":"0"});
  noticeKey = detail = "";
  renderPanel(); paint(); status(); request("draft");
}
// A profile is a one-time action. Keep its state separate from INI edits.
let profileTimer;
function refreshProfile(){
  clearTimeout(profileTimer);
  if($("profile-once"))send("profileStatus");
}
function showProfile(data){
  clearTimeout(profileTimer);
  const button=$("profile-once");
  if(!button)return;
  const help=$("profile-help"),latest=$("profile-latest");
  button.disabled=running;
  button.textContent=t(data.armed?"cancelSong":"recordSong");
  button.onclick=()=>{
    button.disabled=true;
    clearTimeout(profileTimer);
    send(data.armed?"profileCancel":"profileArm");
  };
  const key=data.error?"profileFailed":data.revealError?"profileMissing":
    data.armed?(running?"profileWaiting":"profileReady"):running?"profileRunning":"profileHelp";
  if(help.textContent!==t(key))help.textContent=t(key);
  help.classList.toggle("problem",data.error||data.revealError);
  latest.hidden=!data.latest;
  const name=$("profile-file");
  if(name.textContent!==data.latest)name.textContent=name.title=data.latest;
  if(data.armed&&!data.error)profileTimer=setTimeout(refreshProfile,2000);
}
const settingsActions = {
  showProfile: () => send("profileFolder"),
  edit, editGroup,
  openPatch(name){
    openPanel("patches");
    $("display."+name.toLowerCase())?.focus();
  },
  selectCharacter:portrait.select,
  chooseCharacter: id => send("chooseCharacter\n"+id),
  chooseBackground: id => send("chooseBackground\n"+id),
  checkVideo: (id,path) => send("checkVideo\n"+id+"\n"+path),
  resolution(value) {
    const [width, height] = value.split("×");
    editGroup(()=>{
      edit("display.width", width);
      edit("display.height", height);
    });
  },
  diagnose: diagnosis.open, restore: restoreRendering,
  inventory: () => send("monitors"), identify: () => send("identify")
};
function renderPanel() {
  renderSettings({selected, instrument, bindings, draft, devices, overrides, conversion}, t, settingsActions);
  refreshProfile();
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
  // Send the entire draft. A save can finish between an edit and its undo.
  let message=["start","startAnyway","preview"].includes(command)?command+"\n"+instrument:command;
  for(const id of Object.keys(draft))message+="\n"+id+"="+draft[id];
  send(message);
}
function save(command){
  if(busy||!ready)return;
  busy=true;status();request(command);
}
function showDisplayCheck(data){
  devices=data.monitors;
  renderPanel();
  const dialog=$("display-check"),details=$("check-details");
  const changes=Object.entries(data.changes);
  $("check-title").textContent=t(data.blocked?"checkBlocked":"checkWarning");
  details.replaceChildren();
  for(const issue of data.issues){
    const section=document.createElement("section");
    const heading=document.createElement("strong");
    const message=document.createElement("p");
    heading.textContent=[t(issue.role),issue.device].filter(Boolean).join(" · ");
    message.textContent=t(issue.kind).replace("{game}",issue.requested).replace("{rate}",issue.suggested);
    if(issue.kind==="unsupportedMode")
      message.textContent+="\n"+t("requestedMode")+"  "+issue.requested+"\n"+t("desktopMode")+"  "+issue.desktop;
    section.append(heading,message);
    if(changes.length&&issue.suggested){
      const fix=document.createElement("p");
      fix.className="proposed";
      if(issue.kind==="unsupportedMode")fix.textContent=t("useMode")+"  "+issue.suggested;
      if(issue.kind==="timingMismatch"&&data.changes["display.refresh"])fix.textContent=t("syncTiming")+"  "+issue.suggested;
      if(fix.textContent)section.append(fix);
    }
    details.append(section);
  }
  const apply=$("check-apply"),proceed=$("check-proceed"),editButton=$("check-edit");
  apply.hidden=!changes.length;
  apply.textContent=t("applyStart");
  apply.onclick=()=>{
    dialog.close();
    checkpoint();
    Object.assign(draft,data.changes);
    renderPanel();status();save("start");
  };
  proceed.hidden=data.blocked;
  proceed.textContent=t("startAnyway");
  proceed.onclick=()=>{dialog.close();save("startAnyway");};
  editButton.textContent=t("editDisplays");
  editButton.onclick=()=>{
    dialog.close();
    const issue=data.issues.find(x=>x.kind==="unsupportedMode")||data.issues[0];
    openPanel(issue.kind==="timingMismatch"?"main":issue.role);
  };
  $("check-cancel").textContent=t("cancel");
  $("check-cancel").onclick=()=>dialog.close();
  dialog.showModal();
  (changes.length?apply:editButton).focus();
}
function showLaunch(data){
  $("launch-title").textContent=t("launchOptions");
  $("launch-mode").textContent=$("instrument").selectedOptions[0].text+" · "+(data.routed===undefined?"…":t(data.routed?"launchRouted":"launchSingle"));
  $("launch-help").textContent=t(data.routed===undefined?"automaticLayout":data.routed?"launchRoutes":"launchOverlay");
  if(draft["display.autoplay"]==="1")$("launch-help").textContent+=" "+t("autoPlayHelp");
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
  if(data.type==="videoHint"){
    const input=$(data.field), hint=$(data.field+"-hint");
    if(input && hint && input.value===data.path){
      hint.textContent=t("videoCompatibility").replace("{codec}",data.codec);
      hint.hidden=false;
    }
    return;
  }
  if(portrait.receive(data))return;
  if(data.type==="profileState"){showProfile(data);return;}
  if(diagnosis.receive(data))return;
  if(data.type==="preview"){
    if(--previews===0&&launchDialog.open)showLaunch(data);
    return;
  }
  if(data.type==="gameExit"){
    running=false;refreshProfile();
    noticeKey=data.code?"gameExitError":"";
    detail=data.code?String(data.code):"";
    if(launchDialog.open)request("preview");
    status();return;
  }
  if(data.type==="autosaved"){
    // Leave the DOM, input focus, undo history and any newer edits intact.
    saved=data.fields;conversion=false;
    noticeKey=changed()?"":"saved";detail="";status();return;
  }
  const automatic=!busy;
  busy=false;detail="";
  if(data.type==="displayCheck"){
    showDisplayCheck(data);
  }else if(data.type==="launch"){
    if(data.error)showLaunch(data);
    else {running=true;refreshProfile();noticeKey="gameRunning";}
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
    if(data.reason){noticeKey=data.reason;status();return;}
    const parts=data.field.split(".");
    if(!automatic)openPanel(fieldPanel(data.field));
    const control=$(data.field);
    const level=control?.closest("[data-level]")?.dataset.level;
    if(level&&!automatic){
      const selector=$("background-difficulty");
      selector.value=level;selector.onchange();
    }
    if(control&&!automatic){const box=control.closest("details");if(box)box.open=true;control.focus();}
    noticeKey=data.detail.includes("separate monitor")?"exclusiveError":data.detail.includes("dimensions")?"pairError":"invalid";
    detail=parts[0]==="backgrounds"?t("invalidBackground"):parts[0]==="characters"?t("invalidModel"):locale==="en"?data.detail:(control?.closest("label")?.firstChild?.textContent||data.field);
  }else if(data.type==="error"){noticeKey=data.conflict?"conflict":"fileError";detail=data.conflict?"":data.detail;}
  status();
});
const updateLeaders = createCabinetLabels(roles, openPanel);
function drawLeaders() { updateLeaders(cabinet, roles.includes(selected)?selected:"general"); }
for(const role of studioTabs)$("tab-"+role).onclick=()=>openPanel(role);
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
function reload(){
  busy=true;status();send("reload");
}
$("reload").onclick=()=>{
  if(!changed())return reload();
  send("pauseSave");$("discard").showModal();
};
$("discard").onclose=()=>{if(!busy)send("resumeSave");};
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
$("instrument").onchange=e=>{
  instrument=e.target.value;
  localStorage.setItem("studio.instrument",instrument);
  cabinet?.setInstrument(instrument);
  if(selected==="keyboard")renderPanel();
  paint();
};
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
  if(key==="s"){e.preventDefault();if(!e.shiftKey)save("save");}
  if(key==="z"||key==="y"){
    e.preventDefault();
    $(key==="y"||e.shiftKey?"redo":"undo").click();
  }
});
try{cabinet=mountCabinet($("scene"),{onSelect:openPanel,onViewChange:drawLeaders});cabinet.setInstrument(instrument);}
catch{ $("shortcuts").classList.add("flat");$("reset").hidden=true; }
heading();paint();status();send("language\n"+locale);send("load");
