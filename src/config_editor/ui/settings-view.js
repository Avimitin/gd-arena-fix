const $ = id => document.getElementById(id);
function element(tag,text) {
  const node = document.createElement(tag);
  if(text !== undefined) node.textContent = text;
  return node;
}
function option(value,text) {return new Option(text,value);}
const rates = [60,90,120,144,160,240,360].map(n=>[String(n),n+" Hz"]);
const sizes = ["1280×720","1920×1080","2560×1440","3840×2160"];

export function renderSettings({selected, bindings, draft, devices, overrides, conversion}, t, actions) {
  const pluginOn=draft["outputs.enabled"]==="1";
  const routed=pluginOn && draft["outputs.customrouting"]==="1";
  function ownerNote(parent){
    const note=element("p",t(routed?"ownerPlugin":"ownerSpice"));
    note.className="output-owner";
    parent.append(note);
    return note;
  }
  function select(parent,id,key,items,disabled=false) {
    const label=element("label",t(key)), input=element("select");
    input.id=id;input.disabled=disabled;
    const value=draft[id];
    for(const [v,name] of items)input.add(option(v,name));
    if(!items.some(([v])=>v===value)){
      const current=option(value,t("previous")+" · "+(value||"—"));
      current.disabled=true;input.add(current);
    }
    input.value=value;
    input.onchange=()=>actions.edit(id,input.value);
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
    const label=element("label",t(key)),input=element("input");input.type="number";input.id=id;
    input.value=draft[id];input.disabled=disabled;input.oninput=()=>actions.edit(id,input.value);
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
  function gameRendering(parent){
    const section=element("section"), heading=element("h2",t("rendering"));
    heading.id="game-rendering-title";
    section.setAttribute("aria-labelledby",heading.id);
    section.className="game-rendering";
    parent.append(section);section.append(heading);
    const render=grid(section);
    const size=element("label",t("size")),input=element("select");input.id="display.width";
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
    const p="output."+selected+".", locked=!routed;
    if(selected==="main")gameRendering(parent);
    if(locked)ownerNote(parent);
    const basic=grid(parent);
    toggle(basic,p+"enabled","enabled",locked);
    const monitorOptions=[["primary",t("primary")],...devices.map(m=>[m.id,m.name])];
    select(basic,p+"monitor","monitor",monitorOptions,locked);
    select(basic,p+"mode","mode",choices(["exclusive","exclusive"],["borderless","borderless"]),locked);
    select(basic,p+"fit","fit",choices(["contain","contain"],["stretch","stretch"]),locked);
    const exclusive=draft[p+"mode"].toLowerCase()==="exclusive";
    const automatic=draft[p+"refresh"]==="0";
    const label=element("label");label.className="check";
    const auto=element("input");auto.type="checkbox";auto.checked=automatic;auto.disabled=locked||!exclusive;
    auto.onchange=()=>actions.desktop(selected,auto.checked);
    label.append(auto,document.createTextNode(t("desktop")));basic.append(label);
    if(automatic){
      const rateLabel=element("label",t("refresh")), rate=element("select");
      rate.disabled=true;
      for(const [value,name] of rates)rate.add(option(value,name));
      rate.selectedIndex=-1;
      rateLabel.append(rate);basic.append(rateLabel);
    }else select(basic,p+"refresh","refresh",rates,locked||!exclusive);
    if(selected==="left"||selected==="right"){
      const characters=toggle(basic,p+"renderlive2d","renderCharacters",locked);
      if(selected==="left"){
        const note=element("p",t("leftCharacterNote"));
        note.id="left-character-note";
        characters.setAttribute("aria-describedby",note.id);
        basic.append(note);
      }
    }
    const geom=group(parent,"geometry");
    for(const key of ["width","height","x","y"])number(geom,p+key,key,locked||(exclusive && ["x","y"].includes(key)));
  }
  function backgroundPanel(parent){
    const section=element("section"), heading=element("h2",t("backgrounds"));
    section.id="backgrounds";heading.id="background-heading";
    section.setAttribute("aria-labelledby",heading.id);
    const help=element("p",t(pluginOn?"backgroundHelp":"backgroundDisabled"));
    help.id="background-help";heading.title=help.textContent;
    section.append(heading);
    for(const key of ["songSelect","gameplay","scoreResult"]){
      const id="backgrounds."+key.toLowerCase();
      const row=element("div"),label=element("label",t(key)),input=element("input");
      const browse=element("button",t("browseModel")),reset=element("button","↺");
      label.htmlFor=id;
      input.id=id;input.type="text";input.spellcheck=false;input.maxLength=32766;
      input.value=draft[id];input.placeholder=t("originalBackground");
      input.setAttribute("aria-describedby",help.id);
      browse.setAttribute("aria-label",t(key)+" · "+t("browseModel"));
      reset.title=t(key)+" · "+t("resetModel");
      reset.setAttribute("aria-label",reset.title);
      function sync(){
        reset.disabled=!input.value;
        input.title=input.value||t("backgroundHelp");
      }
      input.oninput=()=>{sync();actions.edit(id,input.value);};
      browse.onclick=()=>actions.chooseBackground(id);
      reset.onclick=()=>{input.value="";input.oninput();input.focus();};
      sync();row.append(label,input,browse,reset);section.append(row);
    }
    section.append(help);parent.append(section);
  }
  function generalPanel(parent){
    const basic=grid(parent);
    toggle(basic,"outputs.enabled","plugin");
    const routing=toggle(basic,"outputs.customrouting","customRouting",!pluginOn);
    const owner=ownerNote(basic);
    owner.id="output-owner";
    routing.setAttribute("aria-describedby",owner.id);
    select(basic,"outputs.missingmonitor","missing",choices(["disable","off"],["primary","primary"]),!routed);
    toggle(basic,"display.diagnostics","diagnostics");
    const speed=element("div");speed.className="startup-options";basic.append(speed);
    for(const name of ["fastStartup","fastLogin"]){
      const input=toggle(speed,"display."+name.toLowerCase(),name);
      input.parentElement.title=t(name+"Help");
    }
    backgroundPanel(parent);
    const buttons=element("div");buttons.className="actions";parent.append(buttons);
    for(const key of ["diagnose","inventory","identify","restore"]) action(buttons,key,actions[key]);
    if(overrides)parent.append(element("p",t("env")+" · "+overrides));
    if(conversion)parent.append(element("p",t("conversion")));
  }
  function characterPanel(parent){
    parent.append(element("h2",t("models")),element("p",t("modelHelp")));
    toggle(parent,"characters.autofit","autoFit");
    if(!pluginOn)parent.append(element("p",t("modelDisabled")));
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
    toggle(parent,"display.keyboardnavigation","navigation");
    if(!pluginOn)parent.append(element("p",t("enablePlugin")));
    const help=element("p",t("captureHelp"));
    const feedback=element("p");
    feedback.id="binding-feedback";
    feedback.setAttribute("role","status");
    parent.append(help,element("p",t("guitarEntry")),feedback);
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
      for(const [key,value] of bindings)actions.edit(field(key),value);
      refresh();
    });
  }
  function files(){
    const fileActions=$("file-actions");
    fileActions.replaceChildren();
    for(const key of ["saveAs","reload","open"]) action(fileActions,key,actions[key]);
  }
  const fields=$("fields"), expanded=[...fields.querySelectorAll("details[open]")].map(n=>n.dataset.group);
  fields.replaceChildren();
  const tabs=["general","keyboard","characters"],general=tabs.includes(selected);
  $("studio-tabs").hidden=!general;
  $("panel-title").classList.toggle("visually-hidden",general);
  for(const role of tabs){
    const button=$("tab-"+role);
    button.textContent=t(role);
    button.setAttribute("aria-pressed",String(role===selected));
  }
  if(general)files();
  $("close").hidden=general;
  $("save-panel").hidden=!general;
  document.body.classList.toggle("editing",!general);
  $("sheet").querySelector("h1").textContent=t(selected);
  if(selected==="characters")characterPanel(fields);
  else if(selected==="keyboard")keyboardPanel(fields);else if(selected==="general")generalPanel(fields);else routePanel(fields);
  for(const box of fields.querySelectorAll("details"))box.open=expanded.includes(box.dataset.group);
}
