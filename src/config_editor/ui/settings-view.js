const $ = id => document.getElementById(id);
let gameplayLevel="gameplay";
function element(tag,text) {
  const node = document.createElement(tag);
  if(text !== undefined) node.textContent = text;
  return node;
}
function option(value,text) {return new Option(text,value);}
const rates = [60,90,120,144,160,240,360].map(n=>[String(n),n+" Hz"]);
const sizes = ["1280×720","1920×1080","2560×1440","3840×2160"];
export const studioTabs=["general","patches","keyboard","characters"];
const patchGroups=[
  ["startup",["fastStartup","fastLogin"]],
  ["controls",["keyboardNavigation","experimentalGuitar2P"]],
  ["scoreResult",["forceResultLive2D"]],
  ["testPlay",["autoPlay"]]
];
const patchField=name=>name==="forceResultLive2D"?"outputs.forceresultlive2d":"display."+name.toLowerCase();
export function fieldPanel(id) {
  const [section,key]=id.split(".");
  if(section==="output")return key;
  if(section==="characters")return "characters";
  if(patchGroups.some(([,names])=>names.some(name=>patchField(name)===id)))return "patches";
  if(section!=="display")return "general";
  if(key.startsWith("key")||key==="premiumexit")return "keyboard";
  return ["width","height","refresh","animationtiming","notesmoothing"].includes(key)?"main":"general";
}

export function outputRates(devices,draft,prefix) {
  const id=draft[prefix+"monitor"].toLowerCase();
  const primary=devices.find(m=>m.primary);
  const selected=id==="primary"?primary:devices.find(m=>[m.id,m.device].some(key=>key.toLowerCase()===id));
  const screen=selected||(draft["outputs.missingmonitor"].toLowerCase()==="primary"?primary:null);
  if(!screen?.modes)return null;
  const width=Number(draft[prefix+"width"])||screen.width;
  const height=Number(draft[prefix+"height"])||screen.height;
  const values=screen.modes.filter(([w,h,hz])=>w===width&&h===height&&hz<=1000).map(mode=>mode[2]);
  return {rates:[...new Set(values)].sort((a,b)=>a-b),desktop:screen.hz};
}

export function renderSettings({selected, instrument, bindings, draft, devices, overrides, conversion}, t, actions) {
  function populate(input,items,value) {
    input.replaceChildren();
    for(const [v,name] of items)input.add(option(v,name));
    if(!items.some(([v])=>v===value)){
      const current=option(value,t("previous")+" · "+(value||"—"));
      current.disabled=true;input.add(current);
    }
    input.value=value;
    input.title=input.selectedOptions[0]?.textContent||"";
  }
  function select(parent,id,key,items,disabled=false) {
    const label=element("label",t(key)+":"), input=element("select");
    input.id=id;input.disabled=disabled;
    populate(input,items,draft[id]);
    input.onchange=()=>{input.title=input.selectedOptions[0].textContent;actions.edit(id,input.value);};
    label.append(input);parent.append(label);return input;
  }
  function choices(...pairs){return pairs.map(([value,key])=>[value,t(key)]);}
  function toggle(parent,id,key,disabled=false){
    const label=element("label");label.className="check";const input=element("input");
    input.type="checkbox";input.checked=draft[id]==="1";input.id=id;input.disabled=disabled;
    input.onchange=()=>actions.edit(id,input.checked?"1":"0");
    label.append(input,document.createTextNode(t(key)));parent.append(label);
    return input;
  }
  function number(parent,id,key,disabled){
    const label=element("label",t(key)+":"),input=element("input");input.type="number";input.id=id;
    input.value=draft[id];input.disabled=disabled;input.oninput=()=>actions.edit(id,input.value);
    label.append(input);parent.append(label);
    return input;
  }
  function grid(parent){const node=element("div");node.className="grid";parent.append(node);return node;}
  function group(parent,key){
    const box=element("details");box.dataset.group=key;
    box.append(element("summary",t(key)));parent.append(box);return grid(box);
  }
  function action(parent,key,click){
    const button=element("button",t(key));button.onclick=click;button.id=key;parent.append(button);
  }
  function section(parent,key){
    const node=element("section"),title=element("h2",t(key));
    title.id=key+"-title";
    node.setAttribute("aria-labelledby",title.id);
    node.append(title);parent.append(node);return node;
  }
  function displayTools(parent){
    const list=element("ul");
    list.className="monitors";
    for(const device of devices){
      const item=element("li",device.name.replace(/^\\\\\.\\/,""));
      item.title=device.name;list.append(item);
    }
    const buttons=element("div");buttons.className="actions";
    for(const key of ["identify","inventory"])action(buttons,key,actions[key]);
    parent.append(list,buttons);
  }
  function gameRendering(parent){
    const section=element("section"), heading=element("h2",t("rendering"));
    heading.id="game-rendering-title";
    section.setAttribute("aria-labelledby",heading.id);
    section.className="game-rendering";
    parent.append(section);section.append(heading);
    const render=grid(section);
    const size=element("label",t("size")+":"),input=element("select");input.id="display.width";
    for(const v of sizes)input.add(option(v,v));
    const current=draft["display.width"]+"×"+draft["display.height"];
    if(!sizes.includes(current)){const old=option(current,t("previous")+" · "+current);old.disabled=true;input.add(old);}
    input.value=current;input.onchange=()=>actions.resolution(input.value);
    size.append(input);render.append(size);
    select(render,"display.refresh","timing",rates);
    select(render,"display.animationtiming","animation",choices(["0","original"],["1","speed"],["2","smooth"]));
    toggle(render,"display.notesmoothing","smoothing");
  }
  function routePanel(parent){
    const p="output."+selected+".";
    if(selected==="main")gameRendering(parent);
    const route=section(parent,"routing");
    const basic=grid(route);
    toggle(basic,p+"enabled","enabled");
    const monitorOptions=[["primary",t("primary")],...devices.map(m=>[m.id,m.name])];
    select(basic,p+"monitor","monitor",monitorOptions);
    select(basic,p+"mode","mode",choices(["exclusive","exclusive"],["borderless","borderless"]));
    select(basic,p+"fit","fit",choices(["contain","contain"],["stretch","stretch"]));
    const exclusive=draft[p+"mode"].toLowerCase()==="exclusive";
    const automatic=draft[p+"refresh"]==="0";
    const label=element("label");label.className="check";
    const auto=element("input");auto.id="desktop-rate";auto.type="checkbox";auto.checked=automatic;auto.disabled=!exclusive;
    label.append(auto,document.createTextNode(t("desktop")));basic.append(label);
    const rate=select(basic,p+"refresh","refresh",[],automatic||!exclusive);
    const hint=element("p");
    hint.id="output-mode-hint";basic.append(hint);
    rate.setAttribute("aria-describedby",hint.id);
    function updateRates(){
      const info=outputRates(devices,draft,p);
      const items=info?info.rates.map(n=>[String(n),n+" Hz"]):rates;
      const current=automatic?info?.desktop:Number(draft[p+"refresh"]);
      populate(rate,items,automatic&&current?String(current):draft[p+"refresh"]);
      if(automatic&&!current)rate.selectedIndex=-1;
      auto.disabled=!exclusive||(automatic&&!items.length);
      const unsupported=info&&!info.rates.includes(current);
      hint.hidden=!exclusive||(!unsupported&&!!info);
      hint.textContent=t(!info?"unknownModes":!items.length?"noRates":"unsupportedMode");
      auto.onchange=()=>actions.edit(p+"refresh",auto.checked?"0":
        String(info?.rates.includes(info.desktop)?info.desktop:(items[0]?.[0]||60)));
    }
    updateRates();
    if(selected==="left"){
      const enabled=draft[p+"enabled"]==="1";
      const characters=enabled ? toggle(basic,p+"renderlive2d","renderCharacters")
                               : toggle(basic,patchField("forceResultLive2D"),"forceResultLive2D");
      const note=element("p",t(enabled?"leftCharacterNote":"forceResultLive2DHelp"));
      note.id="left-character-note";
      characters.setAttribute("aria-describedby",note.id);
      basic.append(note);
    }else if(selected==="right")
      toggle(basic,p+"renderlive2d","renderCharacters");
    const geom=group(route,"geometry");
    for(const key of ["width","height","x","y"]){
      const control=number(geom,p+key,key,(exclusive && ["x","y"].includes(key)));
      if(key==="width"||key==="height")control.addEventListener("input",updateRates);
    }
    displayTools(section(parent,"displays"));
  }
  function backgroundPanel(parent){
    const section=element("section"), heading=element("h2",t("backgrounds"));
    section.id="backgrounds";heading.id="background-heading";
    section.setAttribute("aria-labelledby",heading.id);
    const help=element("p",t("backgroundHelp"));
    help.id="background-help";heading.title=help.textContent;
    section.append(heading);
    const levels=["","Basic","Advanced","Extreme","Master","Rookie Basic","Rookie Advanced"];
    const selector=element("select");
    selector.id="background-difficulty";
    selector.setAttribute("aria-label",t("gameplayLevel"));
    selector.title=t("gameplayLevel");
    for(const level of levels){
      const key="gameplay"+level.replace(" ","").toLowerCase();
      selector.add(option(key,level||t("gameplayAll")));
    }
    selector.value=gameplayLevel;
    selector.onchange=()=>{
      gameplayLevel=selector.value;
      section.querySelectorAll("[data-level]").forEach(row=>row.hidden=row.dataset.level!==gameplayLevel);
    };
    function rowFor(key,name,level=false){
      const id="backgrounds."+key.toLowerCase();
      const row=element("div"),label=element("label",name+":"),input=element("input");
      if(level){
        row.dataset.level=key;
        row.hidden=key!==gameplayLevel;
        label.className="visually-hidden";
      }
      const browse=element("button",t("browseModel")),reset=element("button","↺");
      label.htmlFor=id;
      input.id=id;input.type="text";input.spellcheck=false;input.maxLength=32766;
      input.value=draft[id];input.placeholder=t(level&&key!=="gameplay"?"inheritGameplay":"originalBackground");
      const hint=element("small");
      hint.className="video-hint";hint.id=id+"-hint";hint.setAttribute("role","status");
      input.setAttribute("aria-describedby",help.id+" "+hint.id);
      let timer;
      browse.setAttribute("aria-label",name+" · "+t("browseModel"));
      reset.title=name+" · "+t("resetModel");
      reset.setAttribute("aria-label",reset.title);
      function sync(){
        reset.disabled=!input.value;
        input.title=input.value||input.placeholder;
        clearTimeout(timer);
        hint.hidden=true;hint.textContent="";
        if(/\.(mp4|m4v|mov|wmv|avi|mkv|webm)$/i.test(input.value))
          timer=setTimeout(()=>{if(input.isConnected)actions.checkVideo(id,input.value);},300);
        if(level)selector.querySelector('[value="'+key+'"]').textContent=name+(input.value?" •":"");
      }
      input.oninput=()=>{sync();actions.edit(id,input.value);};
      browse.onclick=()=>actions.chooseBackground(id);
      reset.onclick=()=>{input.value="";input.oninput();input.focus();};
      sync();row.append(label,input,browse,reset,hint);section.append(row);
    }
    rowFor("songSelect",t("songSelect"));
    const line=element("label",t("gameplay")+":");
    line.className="gameplay-level";line.append(selector);section.append(line);
    for(const item of Array.from(selector.options))rowFor(item.value,item.textContent,true);
    rowFor("scoreResult",t("scoreResult"));
    section.append(help);parent.append(section);
  }
  function profilePanel(parent){
    const recording=section(parent,"gameplayProfile");
    recording.id="profile-control";
    const capture=element("button",t("recordSong")),help=element("p",t("profileHelp"));
    capture.id="profile-once";capture.disabled=true;
    capture.setAttribute("aria-describedby","profile-help");
    help.id="profile-help";help.setAttribute("role","status");
    const latest=element("div"),file=element("small"),show=element("button",t("showProfile"));
    latest.id="profile-latest";latest.hidden=true;
    file.id="profile-file";file.setAttribute("aria-live","polite");
    show.id="profile-folder";show.onclick=actions.showProfile;
    show.setAttribute("aria-describedby","profile-file");
    latest.append(element("span",t("profileLatest")),file,show);
    recording.append(capture,help,latest);
  }
  function generalPanel(parent){
    const basic=grid(section(parent,"routing"));
    const help=element("p",t("automaticLayout"));
    help.className="output-owner";
    basic.append(help);
    select(basic,"outputs.missingmonitor","missing",choices(["disable","off"],["primary","primary"]));
    backgroundPanel(parent);
    displayTools(section(parent,"displays"));
    profilePanel(parent);
    const tools=section(parent,"tools");
    toggle(tools,"display.diagnostics","diagnostics");
    const buttons=element("div");buttons.className="actions";tools.append(buttons);
    for(const key of ["diagnose","restore"]) action(buttons,key,actions[key]);
    if(overrides)parent.append(element("p",t("env")+" · "+overrides));
    if(conversion)parent.append(element("p",t("conversion")));
  }
  function patchPanel(parent){
    for(const [group,names] of patchGroups){
      const box=section(parent,group);
      for(const name of names){
        const input=toggle(box,patchField(name),name);
        const help=element("p",t(name+"Help"));
        help.id=name+"-help";
        input.setAttribute("aria-describedby",help.id);
        box.append(help);
      }
    }
    parent.append(element("p",t("patchRestart")));
  }
  function characterPanel(parent){
    parent.append(element("h2",t("models")),element("p",t("modelHelp")));
    toggle(parent,"characters.autofit","autoFit");
    for(const name of ["Rio","Kyoka","Gen"]){
      const id="characters."+name.toLowerCase(), card=element("section"), label=element("label",name);
      const input=element("input"), badge=element("span"), browse=element("button",t("browseModel"));
      const reset=element("button",t("resetModel"));
      card.className="model-card"; label.htmlFor=id;
      input.type="text";input.id=id;input.value=draft[id];input.spellcheck=false;
      input.placeholder=t("originalModel");input.maxLength=32766;
      function sync(){
        const path=input.value.toLowerCase();
        input.title=input.value; reset.disabled=!path;
        badge.textContent=!path?t("originalModel"):path.endsWith(".pmx")?"MMD · PMX":path.endsWith(".model3.json")?"Live2D":"—";
      }
      card.onfocusin=card.onclick=()=>actions.selectCharacter(id);
      input.oninput=()=>{sync();actions.selectCharacter(id);actions.edit(id,input.value);};
      browse.onclick=()=>actions.chooseCharacter(id);
      reset.onclick=()=>{input.value="";input.oninput();input.focus();};
      for(const b of [browse,reset])b.setAttribute("aria-label",name+" · "+b.textContent);
      sync();card.append(label,badge,reset,input,browse);parent.append(card);
    }
    parent.append(element("p",t("modelMotion")));
  }
  function keyboardPanel(parent){
    const field=key=>"display."+key;
    const navigation=element("button",t(draft["display.keyboardnavigation"]==="1"?"navigationOn":"navigationOff"));
    navigation.id="navigation-settings";
    navigation.onclick=()=>actions.openPatch("keyboardNavigation");
    parent.append(navigation);
    const help=element("p",t("captureHelp"));
    const feedback=element("p");
    feedback.id="binding-feedback";
    feedback.setAttribute("role","status");
    parent.append(help,element("p",t(instrument==="drum"?"drumEntry":"guitarEntry")),feedback);
    const rows=new Map();
    function refresh(){
      feedback.textContent="";
      const assigned=[];
      for(const [key,button] of rows){
        const value=draft[field(key)];
        const parts=value.toUpperCase().split("+");
        button.textContent=parts[0]==="OFF"?t("off"):value;
        button.removeAttribute("aria-invalid");
        if(parts[0]==="OFF")continue;
        const conflict=assigned.find(item=>parts.every(k=>item.parts.includes(k))||item.parts.every(k=>parts.includes(k)));
        if(conflict){
          button.setAttribute("aria-invalid","true");
          rows.get(conflict.key).setAttribute("aria-invalid","true");
          feedback.textContent=t("keyConflict")+t(conflict.key)+" / "+t(key);
        }
        assigned.push({key,parts});
      }
    }
    function token(event){
      if(event.ctrlKey||event.altKey||event.metaKey)return "";
      if(/^(Key[A-Z]|Digit[0-9])$/.test(event.code))return event.code.slice(-1);
      if(/^Arrow/.test(event.key))return event.key.slice(5);
      if(event.key===" ")return "Space";
      return /^(F[1-9]|F1[012]|Shift|Enter|Backspace|Home|End|PageUp|PageDown|Insert|Delete|Tab)$/.test(event.key)?event.key:"";
    }
    for(const [key] of bindings){
      if(key==="premiumexit")parent.append(element("h2",t("holdKeys")));
      const row=element("div"),label=element("label",t(key)),button=element("button"),clear=element("button","×");
      row.className="binding-row";
      label.htmlFor=button.id=field(key);
      clear.title=t("clearKey")+" · "+t(key);
      clear.setAttribute("aria-label",clear.title);
      clear.onclick=()=>{actions.edit(button.id,"Off");refresh();};
      rows.set(key,button);
      let pending=null;
      const cancel=()=>{pending=null;button.classList.remove("listening");refresh();};
      button.onclick=()=>{
        button.focus();
        pending=[];
        button.classList.add("listening");
        button.textContent=t("captureNow");
      };
      button.onblur=cancel;
      button.onkeydown=e=>{
        if(!pending)return;
        e.preventDefault();e.stopPropagation();
        if(e.key==="Escape"){cancel();return;}
        if(e.repeat)return;
        const name=token(e);
        if(!name||pending.length>=2||pending.includes(name)){
          cancel();feedback.textContent=t("badKey");return;
        }
        pending.push(name);
        button.textContent=pending.join(" + ");
      };
      button.onkeyup=e=>{
        if(!pending||!pending.includes(token(e)))return;
        e.preventDefault();e.stopPropagation();
        actions.edit(button.id,pending.join("+"));cancel();
      };
      row.append(label,button,clear);
      parent.append(row);
    }
    refresh();
    parent.append(element("p",t("spiceNote")));
    action(parent,"restoreKeys",()=>{
      actions.editGroup(()=>{
        for(const [key,value] of bindings)actions.edit(field(key),value);
      });
      refresh();
    });
  }
  const fields=$("fields"), expanded=[...fields.querySelectorAll("details[open]")].map(n=>n.dataset.group);
  fields.replaceChildren();
  const general=studioTabs.includes(selected);
  $("studio-tabs").hidden=!general;
  $("route-head").hidden=general;
  $("sheet").setAttribute("aria-labelledby",general?"tab-"+selected:"panel-title");
  fields.dataset.pane=selected;
  for(const role of studioTabs){
    const button=$("tab-"+role);
    button.textContent=t(role);
    button.setAttribute("aria-pressed",String(role===selected));
  }
  document.body.classList.toggle("editing",!general);
  $("sheet").querySelector("h1").textContent=t(selected);
  if(selected==="characters")characterPanel(fields);
  else if(selected==="keyboard")keyboardPanel(fields);
  else if(selected==="patches")patchPanel(fields);
  else if(selected==="general")generalPanel(fields);
  else routePanel(fields);
  for(const box of fields.querySelectorAll("details"))box.open=expanded.includes(box.dataset.group);
}
