const $=id=>document.getElementById(id);
const names=["Rio","Kyoka","Gen"];
const key=name=>"characters."+name.toLowerCase();
const limits={scale:[25,300,100,"modelScale"],x:[-100,100,0,"modelX"],y:[-100,100,0,"modelY"]};

export function characterPreview(send,edit,t,editGroup) {
  const root=$("portrait"), image=$("portrait-image"), frame=$("frame"), note=$("portrait-note");
  let slot="", fields={}, timer, sequence=0, source=null, state="portraitEmpty", drag;
  const identity={scale:1,x:0,y:0};
  let native=identity;
  const controls={};
  $("show-rank").onchange=e=>$("score-rank").hidden=!e.target.checked;
  for(const name of names){
    const button=document.createElement("button");
    button.textContent=name;button.onclick=()=>select(key(name));
    $("slot-tabs").append(button);
  }
  function value(axis){
    const [min,max,initial]=limits[axis], v=Number(fields[slot+axis]);
    return Number.isInteger(v)&&v>=min&&v<=max?v:initial;
  }
  function set(axis,v,gesture){
    const [min,max]=limits[axis];
    const next=String(Math.max(min,Math.min(max,Math.round(v))));
    if(next!==fields[slot+axis])edit(slot+axis,next,gesture);
  }
  for(const [axis,[min,max]] of Object.entries(limits)){
    const label=document.createElement("label"), title=document.createElement("span");
    const slider=document.createElement("input"), number=document.createElement("input");
    slider.type="range";number.type="number";
    for(const input of [slider,number]){
      input.min=min;input.max=max;input.step=1;
      input.oninput=()=>{
        const n=input.valueAsNumber;
        if(Number.isInteger(n)&&n>=min&&n<=max)set(axis,n);
      };
      input.onchange=()=>{if(!input.validity.valid||!input.value)input.value=value(axis);};
    }
    label.append(title,slider,number,"%");$("sliders").append(label);
    controls[axis]={slider,number,title};
  }
  function select(id){
    if(slot!==id){slot=id;drag=null;paint();}
  }
  function updateImage(index){
    const path=fields[slot]||"";
    if(source?.index===index&&source.path===path)return;
    source={index,path};clearTimeout(timer);
    const id=String(++sequence);
    image.hidden=true;image.removeAttribute("src");
    state=path?"portraitLoading":"portraitEmpty";
    if(path)timer=setTimeout(()=>send(["characterPreview",id,index,path].join("\n")),160);
  }
  function paint(){
    if(root.hidden)return;
    const index=names.findIndex(name=>key(name)===slot);
    updateImage(index);
    $("preview-heading").textContent=t("resultPreview");
    $("placement-name").textContent=names[index]+" · "+t("placement");
    $("placement-reset").textContent=t("resetPlacement");
    $("preview-hint").textContent=t("portraitHint");
    note.textContent=state?t(state):"";
    note.hidden=!state;
    frame.classList.toggle("ready",!state);
    [...$("slot-tabs").children].forEach((tab,i)=>{
      tab.setAttribute("aria-pressed",String(i===index));
      $(key(names[i]))?.closest(".model-card").classList.toggle("active",i===index);
    });
    for(const [axis,{slider,number,title}] of Object.entries(controls)){
      const text=t(limits[axis][3]);
      title.textContent=text+":";
      number.id=slot+axis;
      for(const input of [slider,number]){
        input.setAttribute("aria-label",text+" (%)");
        if(input.value!==String(value(axis)))input.value=value(axis);
        input.disabled=!fields[slot];
      }
    }
    $("placement-reset").disabled=Object.keys(limits).every(axis=>value(axis)===limits[axis][2]);
    const base=fields["characters.autofit"]==="1"?identity:native;
    const scale=value("scale")/100;
    image.style.transform="translate("+(value("x")+base.x*scale)+"%,"+(value("y")+base.y*scale)+"%) scale("+scale*base.scale+")";
  }
  $("placement-reset").onclick=()=>editGroup(()=>{
    for(const axis of Object.keys(limits))set(axis,limits[axis][2]);
  });
  frame.onpointerdown=e=>{
    if(state||e.button!==0)return;
    frame.setPointerCapture(e.pointerId);
    drag={id:e.pointerId,left:e.clientX,top:e.clientY,x:value("x"),y:value("y")};
  };
  frame.onlostpointercapture=()=>drag=null;
  frame.onpointermove=e=>{
    if(drag?.id!==e.pointerId)return;
    const rect=frame.getBoundingClientRect();
    const dx=e.clientX-drag.left,dy=e.clientY-drag.top;
    if(!drag.moving&&Math.hypot(dx,dy)<3)return;
    drag.moving=true;
    set("x",drag.x+100*dx/rect.width,drag);
    set("y",drag.y+100*dy/rect.height,drag);
  };
  frame.onwheel=e=>{
    if(state||e.ctrlKey||!e.deltaY)return;
    e.preventDefault();set("scale",value("scale")-Math.sign(e.deltaY)*(e.shiftKey?1:5));
  };
  return {
    select,
    render(active,draft){
      root.hidden=!active;
      root.parentElement.classList.toggle("show-portrait",active);
      if(!active){drag=null;return;}
      if(!slot)slot=key(names.find(name=>draft[key(name)])||names[0]);
      fields=draft;
      $("rank-label").textContent=t("showRank");
      paint();
    },
    receive(data){
      if(data.type!=="portrait")return false;
      if(data.id!==String(sequence))return true;
      if(!data.png){state="portraitError";paint();return true;}
      native={scale:data.scale,x:data.x,y:data.y};
      image.onload=()=>{if(data.id===String(sequence)){image.hidden=false;state="";paint();}};
      image.onerror=()=>{if(data.id===String(sequence)){state="portraitError";paint();}};
      image.src="data:image/png;base64,"+data.png;
      return true;
    }
  };
}
