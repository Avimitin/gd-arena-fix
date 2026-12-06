const $ = id => document.getElementById(id);
function element(tag,text) {
  const node = document.createElement(tag);
  if(text !== undefined) node.textContent = text;
  return node;
}

export function renderStatus({dirty, ready, busy, file, noticeKey, conversion, detail}, t) {
  $("save").disabled = !ready || busy;
  $("fields").inert = busy;
  $("save-panel").inert = busy;
  $("file").textContent=file; $("file").title=file;
  const msg=noticeKey?t(noticeKey):dirty?t("pending"):conversion?t("conversion"):"";
  $("notice").textContent=[msg,detail].filter(Boolean).join(" ");
  $("notice").classList.toggle("error",["invalid","pairError","exclusiveError","conflict","fileError"].includes(noticeKey));
}

export function renderCabinet({roles, draft, instrument, selected, cabinet}, t){
  const maps={};
  const routed=draft["outputs.enabled"]==="1" && draft["outputs.customrouting"]==="1";
  for(const role of roles){
    const prefix="output."+role+".";
    const side=role==="left"||role==="right";
    const show=routed && draft[prefix+"enabled"]==="1";
    const character=draft[prefix+"renderlive2d"]!=="0";
    let texture=role==="main"?"drum":role;
    if(side && !character) texture=role+"-stage";
    else if(side && instrument==="guitar") texture="guitar-"+role;
    maps[role]=routed ? (show ? texture : null) : "spice2x";
    const button=$("pick-"+role);
    if(button){
      button.querySelector("strong").textContent=t(role);
      button.querySelector("small").textContent=routed?t(show?"outputOn":"outputOff"):"Spice2x";
      button.dataset.enabled=String(show);
      button.setAttribute("aria-expanded",String(selected===role));
    }
  }
  cabinet?.setState(roles.includes(selected)?selected:null,maps);
  const canvas=$("scene").querySelector("canvas");
  if(canvas) canvas.setAttribute("aria-label",$("instrument").selectedOptions[0].text+" · "+t("cabinet"));
}

export function renderHeading({locale, instrument, cabinet}, t){
  document.documentElement.lang=locale;
  $("language").value=locale;$("language").setAttribute("aria-label",t("language"));
  $("instrument").value=instrument;$("instrument").setAttribute("aria-label",t("cabinet"));
  $("hint").textContent=t(cabinet?"hint":"flat");
  $("save").textContent=t("save");$("path-label").textContent=t("path");
  for(const id of ["close","reset"]){$(id).title=t(id);$(id).setAttribute("aria-label",t(id));}
}

export function createCabinetLabels(roles, onSelect) {
  const leaders=new Map();
  const svgElement=tag=>document.createElementNS("http://www.w3.org/2000/svg",tag);
  for(const role of roles){
    const button=element("button");
    button.id="pick-"+role;
    button.setAttribute("aria-controls","sheet");
    button.onclick=()=>onSelect(role);
    button.append(element("strong"),element("small"));
    $("shortcuts").append(button);
    const line=svgElement("polyline"), dot=svgElement("circle");
    dot.setAttribute("r","3.5");
    $("leaders").append(line,dot);
    leaders.set(role,{button,line,dot});
  }
  return function drawLeaders(cabinet, selected){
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
  };
}
