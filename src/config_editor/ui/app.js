import {mountCabinet} from "./cabinet.js";
import {initialLanguage,translate} from "./i18n.js";

const $ = id => document.getElementById(id);
const bridge = window.chrome.webview;
const send = command => bridge.postMessage(command);
const roles = ["main","left","right","touch"];
const rates = [60,90,120,144,160,240,360].map(n=>[String(n),n+" Hz"]);
const sizes = ["1280×720","1920×1080","2560×1440","3840×2160"];
let locale = initialLanguage();
const t = key => translate(locale,key);
let saved = {}, draft = {}, devices = [], selected = "general", cabinet;
let file = "", overrides = "", conversion = false, busy = false, ready = false;
let noticeKey = "", detail = "", lastDirty = false;
let instrument = localStorage.getItem("studio.instrument") === "guitar" ? "guitar":"drum";
function element(tag,text) {
  const node = document.createElement(tag);
  if(text !== undefined) node.textContent = text;
  return node;
}
function option(value,text) {return new Option(text,value);}
function changed() {return Object.keys(saved).some(id=>saved[id] !== draft[id]);}
function status(){
  const dirty=changed();
  if(dirty !== lastDirty){send(dirty?"dirty":"clean");lastDirty=dirty;}
  $("save").disabled = !ready || busy;
  $("file").textContent=file; $("file").title=file;
  const msg=noticeKey?t(noticeKey):dirty?t("pending"):conversion?t("conversion"):"";
  $("notice").textContent=[msg,detail].filter(Boolean).join(" ");
  $("notice").classList.toggle("error",["invalid","pairError","exclusiveError","conflict","fileError"].includes(noticeKey));
}
function paint(){
  const maps={};
  for(const role of roles){
    const prefix="output."+role+".";
    const side=role==="left"||role==="right";
    const show=draft["outputs.enabled"]==="1" && draft[prefix+"enabled"]==="1";
    const character=draft[prefix+"renderlive2d"]!=="0";
    let texture=role==="main"?"drum":role;
    if(side && !character) texture=role+"-stage";
    else if(side && instrument==="guitar") texture="guitar-"+role;
    maps[role]=show?texture:null;
    const button=$("pick-"+role);
    if(button){
      button.querySelector("strong").textContent=t(role);
      button.querySelector("small").textContent=t(show?"outputOn":"outputOff");
      button.dataset.enabled=String(show);
      button.setAttribute("aria-expanded",String(selected===role));
    }
  }
  cabinet?.setState(roles.includes(selected)?selected:null,maps);
  const canvas=$("scene").querySelector("canvas");
  if(canvas) canvas.setAttribute("aria-label",$("instrument").selectedOptions[0].text+" · "+t("cabinet"));
}
function heading(){
  document.documentElement.lang=locale;
  $("language").value=locale;$("language").setAttribute("aria-label",t("language"));
  $("instrument").value=instrument;$("instrument").setAttribute("aria-label",t("cabinet"));
  $("hint").textContent=t(cabinet?"hint":"flat");
  $("save").textContent=t("save");$("path-label").textContent=t("path");
  for(const id of ["close","reset"]){$(id).title=t(id);$(id).setAttribute("aria-label",t(id));}
}
function edit(id,value){
  draft[id]=value;noticeKey="";detail="";paint();status();
}
function select(parent,id,key,items,after,disabled=false) {
  const label=element("label",t(key)), input=element("select");
  input.id=id;input.disabled=disabled;
  const value=draft[id];
  for(const [v,name] of items)input.add(option(v,name));
  if(!items.some(([v])=>v===value)){
    const current=option(value,t("previous")+" · "+(value||"—"));
    current.disabled=true;input.add(current);
  }
  input.value=value;
  input.onchange=()=>{edit(id,input.value);after?.(input.value);};
  label.append(input);parent.append(label);return input;
}
function choices(...pairs){return pairs.map(([value,key])=>[value,t(key)]);}
function toggle(parent,id,key,after,disabled=false){
  const label=element("label");label.className="check";const input=element("input");
  input.type="checkbox";input.checked=draft[id]==="1";input.id=id;input.disabled=disabled;
  input.onchange=()=>{edit(id,input.checked?"1":"0");after?.();};
  label.append(input,document.createTextNode(t(key)));parent.append(label);
}
function number(parent,id,key,disabled){
  const label=element("label",t(key)),input=element("input");input.type="number";input.id=id;
  input.value=draft[id];input.disabled=disabled;input.oninput=()=>edit(id,input.value);
  label.append(input);parent.append(label);
}
function grid(parent){const node=element("div");node.className="grid";parent.append(node);return node;}
function group(parent,key){
  const box=element("details");box.dataset.group=key;
  box.append(element("summary",t(key)));parent.append(box);return grid(box);
}
function action(parent,key,click){
  const button=element("button",t(key));button.onclick=click;parent.append(button);
}
function routePanel(parent){
  const p="output."+selected+".", locked=draft["outputs.enabled"]!=="1";
  if(locked)parent.append(element("p",t("pluginOff")));
  const basic=grid(parent);
  toggle(basic,p+"enabled","enabled",null,locked);
  const monitorOptions=[["primary",t("primary")],...devices.map(m=>[m.id,m.name])];
  select(basic,p+"monitor","monitor",monitorOptions,null,locked);
  select(basic,p+"mode","mode",choices(["exclusive","exclusive"],["borderless","borderless"]),mode=>{
    if(mode==="exclusive"){edit(p+"x","0");edit(p+"y","0");}
    renderPanel();
  },locked);
  select(basic,p+"fit","fit",choices(["contain","contain"],["stretch","stretch"]),null,locked);
  const exclusive=draft[p+"mode"].toLowerCase()==="exclusive";
  const automatic=draft[p+"refresh"]==="0";
  const label=element("label");label.className="check";
  const auto=element("input");auto.type="checkbox";auto.checked=automatic;auto.disabled=locked||!exclusive;
  auto.onchange=()=>{edit(p+"refresh",auto.checked?"0":"60");renderPanel();};
  label.append(auto,document.createTextNode(t("desktop")));basic.append(label);
  if(automatic){
    const rateLabel=element("label",t("refresh")), rate=element("select");
    rate.disabled=true;
    for(const [value,name] of rates)rate.add(option(value,name));
    rate.selectedIndex=-1;
    rateLabel.append(rate);basic.append(rateLabel);
  }else select(basic,p+"refresh","refresh",rates,null,locked||!exclusive);
  if(selected==="left"||selected==="right")toggle(basic,p+"renderlive2d","characters",null,locked);
  const geom=group(parent,"geometry");
  for(const key of ["width","height","x","y"])number(geom,p+key,key,locked||(exclusive && ["x","y"].includes(key)));
  if(selected==="main"){
    const render=group(parent,"rendering");
    const size=element("label",t("size")),input=element("select");input.id="display.width";
    for(const v of sizes)input.add(option(v,v));
    const current=draft["display.width"]+"×"+draft["display.height"];
    if(!sizes.includes(current)){const old=option(current,t("previous")+" · "+current);old.disabled=true;input.add(old);}
    input.value=current;input.onchange=()=>{const [w,h]=input.value.split("×");edit("display.width",w);edit("display.height",h);};
    size.append(input);render.append(size);
    select(render,"display.refresh","timing",rates);
    select(render,"display.animationtiming","animation",choices(["0","original"],["1","speed"],["2","smooth"]));
    toggle(render,"display.notesmoothing","smoothing");
  }
}
function generalPanel(parent){
  const basic=grid(parent);
  toggle(basic,"outputs.enabled","plugin",()=>{
    if(draft["outputs.enabled"]==="1" && draft["display.refresh"]==="60" && draft["display.animationtiming"]==="0"){
      Object.assign(draft,{"display.refresh":"120","display.animationtiming":"2","display.notesmoothing":"1"});
      status();
    }
    renderPanel();
  });
  select(basic,"outputs.missingmonitor","missing",choices(["disable","off"],["primary","primary"]),null,draft["outputs.enabled"]!=="1");
  toggle(basic,"display.diagnostics","diagnostics");
  const actions=element("div");actions.className="actions";parent.append(actions);
  action(actions,"inventory",()=>send("monitors"));action(actions,"identify",()=>send("identify"));
  action(actions,"restore",()=>{
    Object.assign(draft,{"display.width":"3840","display.height":"2160","display.refresh":"60","display.animationtiming":"0",
      "display.notesmoothing":"0","display.diagnostics":"0","display.disablelive2d":"0","display.disablesidecompositing":"0",
      "output.left.renderlive2d":"1","output.right.renderlive2d":"1"});noticeKey=detail="";renderPanel();paint();status();
  });
  action(actions,"saveAs",()=>save("saveAs"));
  action(actions,"reload",()=>{if(!changed()||confirm(t("discard")))send("reload");});
  action(actions,"open",()=>send("open"));
  if(overrides)parent.append(element("p",t("env")+" · "+overrides));
  if(conversion)parent.append(element("p",t("conversion")));
}
function renderPanel(){
  const fields=$("fields"), expanded=[...fields.querySelectorAll("details[open]")].map(n=>n.dataset.group);
  fields.replaceChildren();
  const general=selected==="general";
  $("close").hidden=general;
  $("save-panel").hidden=!general;
  document.body.classList.toggle("editing",!general);
  $("sheet").querySelector("h1").textContent=t(selected);
  if(selected==="general")generalPanel(fields);else routePanel(fields);
  for(const box of fields.querySelectorAll("details"))box.open=expanded.includes(box.dataset.group);
}
function openPanel(role){
  if(!ready||busy)return;
  selected=role;renderPanel();paint();$("sheet").scrollTop=0;
  (role==="general"?$("panel-title"):$("close")).focus({preventScroll:true});
}
function closePanel(){
  const previous=selected;
  openPanel("general");
  $("pick-"+previous)?.focus({preventScroll:true});
}
function save(command){
  if(busy||!ready)return;
  const edits=Object.entries(draft).filter(([id,val])=>saved[id]!==val).map(([id,val])=>id+"="+val);
  busy=true;$("fields").inert=true;status();send([command,...edits].join("\n"));
}
function finish(){busy=false;$("fields").inert=false;}
bridge.addEventListener("message",({data})=>{
  finish();detail="";
  if(data.type==="state"){
    ready=true;saved=data.fields;draft={...saved};devices=data.monitors;file=data.path;overrides=data.overrides;conversion=data.convert;
    noticeKey=data.saved?"saved":"";renderPanel();paint();
  }else if(data.type==="monitors"){devices=data.monitors;renderPanel();}
  else if(data.type==="invalid"){
    const parts=data.field.split(".");
    openPanel(parts[0]==="output"?parts[1]:["width","height","refresh","animationtiming","notesmoothing"].includes(parts[1])?"main":"general");
    const control=$(data.field);if(control){const box=control.closest("details");if(box)box.open=true;control.focus();}
    noticeKey=data.detail.includes("separate monitor")?"exclusiveError":data.detail.includes("dimensions")?"pairError":"invalid";
    detail=locale==="en"?data.detail:(control?.closest("label")?.firstChild?.textContent||data.field);
  }else if(data.type==="error"){noticeKey=data.conflict?"conflict":"fileError";detail=data.conflict?"":data.detail;}
  status();
});
const leaders=new Map();
const svgElement=tag=>document.createElementNS("http://www.w3.org/2000/svg",tag);
for(const role of roles){
  const button=element("button");
  button.id="pick-"+role;
  button.setAttribute("aria-controls","sheet");
  button.onclick=()=>openPanel(role);
  button.append(element("strong"),element("small"));
  $("shortcuts").append(button);
  const line=svgElement("polyline"), dot=svgElement("circle");
  dot.setAttribute("r","3.5");
  $("leaders").append(line,dot);
  leaders.set(role,{button,line,dot});
}
function drawLeaders(){
  if(!cabinet || selected!=="general")return;
  const positions=cabinet.getScreenPositions();
  const overlay=$("leaders").getBoundingClientRect();
  const scene=$("scene").getBoundingClientRect();
  for(const [role,{button,line,dot}] of leaders){
    const card=button.getBoundingClientRect();
    const left=role==="main" || role==="left";
    const x=(left?card.right:card.left)-overlay.left;
    const y=card.top+card.height/2-overlay.top;
    const endX=positions[role].x+scene.left-overlay.left;
    const endY=positions[role].y+scene.top-overlay.top;
    const bend=x+(endX-x)*0.3;
    line.setAttribute("points",`${x},${y} ${bend},${y} ${endX},${endY}`);
    dot.setAttribute("cx",endX);dot.setAttribute("cy",endY);
  }
}
$("close").onclick=closePanel;
$("save").onclick=()=>save("save");$("reset").onclick=()=>{if(selected!=="general")closePanel();cabinet?.reset();};
$("instrument").onchange=e=>{instrument=e.target.value;localStorage.setItem("studio.instrument",instrument);cabinet?.setInstrument(instrument);paint();};
$("language").onchange=e=>{locale=e.target.value;localStorage.setItem("studio.locale",locale);send("language\n"+locale);heading();renderPanel();paint();detail="";status();};
document.addEventListener("keydown",e=>{
  if(e.key==="Escape"&&selected!=="general")closePanel();
  if(e.ctrlKey&&e.key.toLowerCase()==="s"){e.preventDefault();save("save");}
});
try{cabinet=mountCabinet($("scene"),{onSelect:openPanel,onViewChange:drawLeaders});cabinet.setInstrument(instrument);}
catch{ $("shortcuts").classList.add("flat");$("reset").hidden=true; }
heading();paint();status();send("language\n"+locale);send("load");
