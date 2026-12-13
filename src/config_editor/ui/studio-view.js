const $ = id => document.getElementById(id);
function element(tag,text) {
  const node = document.createElement(tag);
  if(text !== undefined) node.textContent = text;
  return node;
}

export function renderStatus({dirty, ready, busy, file, noticeKey, conversion, detail}, t) {
  for(const id of ["save","saveAs","reload","open"])$(id).disabled=!ready||busy;
  $("fields").inert = $("portrait").inert = busy;
  if($("file").title!==file){
    const split=file.lastIndexOf("\\")+1;
    $("file").replaceChildren(element("span",file.slice(0,split)),element("strong",file.slice(split)));
    $("file").title=file;
  }
  const msg=noticeKey?t(noticeKey):dirty?t("pending"):conversion?t("conversion"):"";
  const text=[msg,detail].filter(Boolean).join(" ");
  if($("notice").textContent!==text)$("notice").textContent=text;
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
  if(canvas){
    canvas.tabIndex=roles.includes(selected)?-1:0;
    canvas.setAttribute("aria-label",$("instrument").selectedOptions[0].text+" · "+t("cabinet"));
    canvas.title=t("rotation");
  }
}

export function renderHeading({locale, instrument, cabinet}, t){
  document.documentElement.lang=locale;
  $("language").value=locale;$("language").setAttribute("aria-label",t("language"));
  $("instrument").value=instrument;$("instrument").setAttribute("aria-label",t("cabinet"));
  $("launch-options").querySelector("span").textContent=t("launchOptions");
  for(const id of ["undo","redo"])$(id).querySelector("span").textContent=t(id);
  $("hint").textContent=t(cabinet?"hint":"flat");
  for(const key of ["open","reload","saveAs","save","cancel"])$(key).textContent=t(key);
  $("path-label").textContent=t("path");
  $("reset").querySelector("span").textContent=t("reset");
  $("close").querySelector("span").textContent=t("general");
  $("discard-title").textContent=t("discard");
  $("discard-help").textContent=t("discardHelp");
  $("discard-confirm").textContent=t("discardChanges");
  for(const [id,key,shortcut] of [["undo","undo","Ctrl+Z"],["redo","redo","Ctrl+Y"],["save","save","Ctrl+S"],
    ["saveAs","saveAs","Ctrl+Shift+S"],["previous-output","previousOutput"],["next-output","nextOutput"]]){
    $(id).title=[t(key),shortcut].filter(Boolean).join(" · ");
    $(id).setAttribute("aria-label",t(key));
  }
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
