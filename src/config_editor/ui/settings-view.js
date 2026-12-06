const $ = id => document.getElementById(id);
function element(tag,text) {
  const node = document.createElement(tag);
  if(text !== undefined) node.textContent = text;
  return node;
}
function option(value,text) {return new Option(text,value);}
const rates = [60,90,120,144,160,240,360].map(n=>[String(n),n+" Hz"]);
const sizes = ["1280×720","1920×1080","2560×1440","3840×2160"];

export function renderSettings({selected, draft, devices, overrides, conversion}, t, actions) {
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
      const characters=toggle(basic,p+"renderlive2d","characters",locked);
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
  function generalPanel(parent){
    const basic=grid(parent);
    toggle(basic,"outputs.enabled","plugin");
    const routing=toggle(basic,"outputs.customrouting","customRouting",!pluginOn);
    const owner=ownerNote(basic);
    owner.id="output-owner";
    routing.setAttribute("aria-describedby",owner.id);
    select(basic,"outputs.missingmonitor","missing",choices(["disable","off"],["primary","primary"]),!routed);
    toggle(basic,"display.diagnostics","diagnostics");
    const buttons=element("div");buttons.className="actions";parent.append(buttons);
    for(const key of ["diagnose","inventory","identify","restore"]) action(buttons,key,actions[key]);
    const fileActions=$("file-actions");
    fileActions.replaceChildren();
    for(const key of ["saveAs","reload","open"]) action(fileActions,key,actions[key]);
    if(overrides)parent.append(element("p",t("env")+" · "+overrides));
    if(conversion)parent.append(element("p",t("conversion")));
  }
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
