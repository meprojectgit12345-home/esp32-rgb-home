#pragma once

// Сторінка керування стрічкою
static const char LED_PAGE[] = R"rawliteral(<!DOCTYPE html>
<html>
<head>
  <meta charset="utf-8">
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>LC Control</title>
  <style>
    :root{
      --wine1:#3a0a1a; --wine2:#8b0012; --wine3:#4a0011;
      --accent:#c81049; --accent2:#ff2e63; --glow: rgba(200,16,73,0.45);
      --bg:#0a0a0d; --txt:#eee; --sub:#9a9aa4;
    }
    *{box-sizing:border-box;}
    html,body{margin:0;padding:0;height:100%;background:var(--bg);overflow-x:hidden;}
    body{
      font-family:'Segoe UI',Arial,sans-serif;color:var(--txt);
      background:radial-gradient(circle at 50% 0%, #17070d 0%, #0a0a0d 60%);
      min-height:100vh; padding:18px 12px 52px;
    }
    #introOverlay{
      position:fixed; inset:0; background:#000; z-index:9999;
      transition:opacity .35s ease;
    }
    :root{
      --sq:40vmin;
      --off:calc(var(--sq) / 4);
      --cell:calc(var(--sq) / 2);
      --ls:var(--cell);
    }
    .letter{
      position:absolute; top:50%; left:50%;
      width:var(--cell); height:var(--cell);
      display:grid; place-items:center;
      font-weight:900; font-size:var(--ls); line-height:.82;
      background:linear-gradient(120deg, var(--wine1), var(--wine2), var(--accent2), var(--wine3));
      background-size:300% 300%;
      -webkit-background-clip:text; background-clip:text; color:transparent;
      filter:drop-shadow(0 0 18px var(--glow));
      will-change:transform, opacity;
    }
    @keyframes shimmer{ 0%{background-position:0% 50%;} 100%{background-position:200% 50%;} }
    @keyframes flyL{
      0%   { transform:translate(-50%,-50%) translate(calc(50vw + var(--cell)), calc(-1 * var(--off))); opacity:0; animation-timing-function:cubic-bezier(.12,.82,.3,1); }
      5%   { opacity:1; }
      50%  { transform:translate(-50%,-50%) translate(calc(-1 * var(--off)), calc(-1 * var(--off)));     opacity:1; animation-timing-function:cubic-bezier(.7,0,.95,.35); }
      95%  { opacity:1; }
      100% { transform:translate(-50%,-50%) translate(calc(-1 * var(--off)), calc(50vh + var(--cell)));  opacity:0; }
    }
    @keyframes flyC{
      0%   { transform:translate(-50%,-50%) translate(calc(-50vw - var(--cell)), var(--off)); opacity:0; animation-timing-function:cubic-bezier(.12,.82,.3,1); }
      5%   { opacity:1; }
      50%  { transform:translate(-50%,-50%) translate(var(--off), var(--off));                          opacity:1; animation-timing-function:cubic-bezier(.7,0,.95,.35); }
      95%  { opacity:1; }
      100% { transform:translate(-50%,-50%) translate(var(--off), calc(-50vh - var(--cell)));           opacity:0; }
    }
    .letter-l{ animation:flyL 1s linear forwards, shimmer 3s linear infinite; transform:translateZ(0); }
    .letter-c{ animation:flyC 1s linear forwards, shimmer 3s linear infinite; transform:translateZ(0); }

    #revealDot{
      position:fixed; top:50%; left:50%; width:65px; height:65px; border-radius:50%;
      transform:translate(-50%,-50%) scale(0); z-index:10000;
      background:conic-gradient(red,yellow,lime,cyan,blue,magenta,red);
      box-shadow:0 0 40px 14px rgba(255,255,255,.55);
      opacity:0; transition:transform .35s cubic-bezier(.2,.9,.3,1.4), opacity .25s ease;
    }
    #revealDot.show{ transform:translate(-50%,-50%) scale(1); opacity:1; }
    #revealDot.hide{ opacity:0; transform:translate(-50%,-50%) scale(4); }

    #app{
      max-width:720px; margin:0 auto;
      clip-path:circle(0% at 50% 50%);
      transition:clip-path .5s ease;
    }
    #app.reveal{ clip-path:circle(150% at 50% 50%); }

    .app-header{padding:8px 6px 18px;}
    .eyebrow{display:block;text-align:center;color:var(--accent2);font-size:10px;font-weight:800;letter-spacing:2px;margin-bottom:6px;}
    h2{margin:0; text-align:center; font-size:27px; letter-spacing:.4px;
       background:linear-gradient(90deg,var(--wine2),var(--accent2));
       -webkit-background-clip:text; background-clip:text; color:transparent; font-weight:900;}

    .section{margin-top:16px;padding:18px;border-radius:20px;background:linear-gradient(145deg,rgba(32,18,25,.96),rgba(14,10,13,.96));
      box-shadow:0 12px 28px rgba(0,0,0,.25),inset 0 0 0 1px rgba(255,255,255,.045);}
    .title{font-size:11px;text-transform:uppercase;letter-spacing:1.5px;color:var(--sub);margin-bottom:14px;font-weight:800;}

    .power-container{display:flex;justify-content:space-between;align-items:center;gap:16px;
      background:linear-gradient(110deg,rgba(139,0,18,.45),rgba(26,14,20,.75)); padding:16px 18px;border-radius:15px;
      box-shadow:inset 0 0 0 1px rgba(255,255,255,.06);}
    .power-label{display:block;font-size:16px;font-weight:800;}
    .power-sub{display:block;color:var(--sub);font-size:12px;margin-top:3px;}
    .switch{position:relative;display:inline-block;width:58px;height:32px;flex:0 0 auto;}
    .switch input{opacity:0;width:0;height:0;}
    .toggle-slider{position:absolute;inset:0;background:#3a2530;transition:.3s;border-radius:28px;}
    .toggle-slider:before{position:absolute;content:"";height:24px;width:24px;left:4px;bottom:4px;background:#fff;transition:.3s;border-radius:50%;box-shadow:0 2px 7px rgba(0,0,0,.35);}
    input:checked + .toggle-slider{background:linear-gradient(90deg,var(--wine2),var(--accent2));}
    input:checked + .toggle-slider:before{transform:translateX(26px);}

    .color-grid{display:grid;grid-template-columns:1fr;gap:12px;}
    .color-panel{padding:14px 12px 12px;border-radius:15px;background:rgba(0,0,0,.18);box-shadow:inset 0 0 0 1px rgba(255,255,255,.045);}
    .color-panel-head{display:flex;align-items:center;justify-content:space-between;margin-bottom:10px;}
    .color-panel-name{font-size:14px;font-weight:800;}
    .wheel-wrap{display:flex;align-items:center;justify-content:center;gap:18px;flex-wrap:wrap;}
    #wheelCanvas,#bgWheelCanvas{border-radius:50%;box-shadow:0 0 25px var(--glow);cursor:crosshair;touch-action:none;width:170px;height:170px;}
    .valcol{display:flex;flex-direction:column;align-items:center;gap:8px;}
    #valSlider{writing-mode:vertical-lr;direction:rtl;width:22px;height:150px;accent-color:var(--accent2);}
    #bgValSlider{writing-mode:vertical-lr;direction:rtl;width:22px;height:150px;accent-color:var(--accent2);}
    #swatch,#bgSwatch{width:40px;height:40px;border-radius:50%;box-shadow:0 0 16px var(--glow), inset 0 0 0 2px rgba(255,255,255,.15);}

    .bg-tools{display:flex;align-items:center;justify-content:center;gap:9px;margin-top:10px;}
    input[type="color"]{-webkit-appearance:none;border:none;width:30px;height:30px;border-radius:50%;cursor:pointer;background:transparent;}
    input[type="color"]::-webkit-color-swatch-wrapper{padding:0;}
    input[type="color"]::-webkit-color-swatch{border:2px solid rgba(255,255,255,.15);border-radius:50%;}
    .bg-label{font-size:12px;color:var(--sub);}

    .presets-title{font-size:11px;color:var(--sub);font-weight:700;margin:15px 0 9px;}
    .presets{display:flex;gap:10px;justify-content:space-between;flex-wrap:wrap;}
    .preset{width:32px;height:32px;border-radius:50%;cursor:pointer;box-shadow:0 0 8px rgba(0,0,0,.6), inset 0 0 0 1px rgba(255,255,255,.2);
      transition:transform .15s;}
    .preset:hover{transform:scale(1.15);}

    .slider-group{margin-bottom:18px;}
    .slider-group:last-child{margin-bottom:0;}
    .slider-label{display:flex;justify-content:space-between;font-size:13px;color:#ddd;margin-bottom:8px;font-weight:650;}
    .slider-label span:last-child{color:#fff;background:rgba(255,255,255,.08);border-radius:8px;min-width:32px;padding:2px 7px;text-align:center;font-variant-numeric:tabular-nums;}
    input[type="range"]{width:100%;accent-color:var(--accent2);background:#2a1a20;border-radius:5px;height:7px;outline:none;}

    .btn-group{display:grid;grid-template-columns:1fr 1fr;gap:9px;}
    .btn{padding:13px 13px;border:none;border-radius:12px;
      background:linear-gradient(145deg,#171016,#100b0e); color:#fff;font-size:14px;cursor:pointer;
      text-align:left;transition:.2s;display:flex;justify-content:space-between;align-items:center;gap:8px;
      box-shadow:inset 0 0 0 1px rgba(255,255,255,.04);}
    .btn:hover{background:linear-gradient(145deg,#221419,#150d10);}
    .btn.active{box-shadow:0 0 0 2px var(--accent2), 0 0 16px var(--glow); background:linear-gradient(145deg,#2a1420,#170a10);}

    .reset-btn{margin-top:18px;width:100%;padding:13px;border:none;border-radius:12px;
      background:transparent;color:var(--sub);border:1px solid rgba(255,255,255,.08);cursor:pointer;font-size:13px;}
    .reset-btn:hover{color:#fff;border-color:var(--accent2);}
    @media (min-width:600px){
      body{padding:28px 20px 60px;}
      .color-grid{grid-template-columns:1fr 1fr;}
      .wheel-wrap{gap:12px;}
    }
    @media (max-width:360px){.section{padding:15px}.btn-group{grid-template-columns:1fr}.wheel-wrap{gap:12px}}
  </style>
</head>
<body>

<div id="introOverlay">
  <div class="letter letter-l">L</div>
  <div class="letter letter-c">C</div>
</div>
<div id="revealDot"></div>

<div id="app">
  <header class="app-header">
    <span class="eyebrow">LC • LED CONTROL</span>
    <h2>Керування стрічкою</h2>
  </header>

  <div class="section">
    <div class="power-container">
      <div>
        <span class="power-label">Живлення стрічки</span>
        <span class="power-sub">Увімкнути або вимкнути світло</span>
      </div>
    <label class="switch">
      <input type="checkbox" id="powerToggle" onchange="sendParam('power', this.checked ? 1 : 0)">
      <span class="toggle-slider"></span>
    </label>
    </div>
  </div>

  <div class="section">
    <div class="title">Колір</div>
    <div class="color-grid">
      <div class="color-panel">
        <div class="color-panel-head">
          <span class="color-panel-name">Колір стрічки</span>
          <div id="swatch" aria-label="Поточний колір стрічки"></div>
        </div>
        <div class="wheel-wrap">
          <canvas id="wheelCanvas" width="170" height="170" aria-label="Палітра кольору стрічки"></canvas>
          <div class="valcol">
            <input type="range" id="valSlider" min="0" max="100" value="100" oninput="onValChange()" aria-label="Яскравість кольору стрічки">
            <span class="bg-label">Яскравість</span>
          </div>
        </div>
      </div>
      <div class="color-panel">
        <div class="color-panel-head">
          <span class="color-panel-name">Фон вогника</span>
          <div id="bgSwatch" aria-label="Поточний колір фону"></div>
        </div>
        <div class="wheel-wrap">
          <canvas id="bgWheelCanvas" width="170" height="170" aria-label="Палітра фону вогника"></canvas>
          <div class="valcol">
            <input type="range" id="bgValSlider" min="0" max="100" value="0" oninput="onBgValChange()" aria-label="Яскравість фону вогника">
            <span class="bg-label">Яскравість</span>
          </div>
        </div>
        <div class="bg-tools">
          <input type="color" id="bgPicker" value="#000000" onchange="syncBgFromPicker(this.value)" aria-label="Точний вибір кольору фону">
          <span class="bg-label">Точний вибір кольору</span>
        </div>
      </div>
    </div>
    <div class="presets-title">Швидкий вибір кольору стрічки</div>
    <div class="presets" id="presets"></div>
  </div>

  <div class="section">
    <div class="title">Параметри стрічки</div>
    <div class="slider-group">
      <div class="slider-label"><span>Яскравість</span><span id="brightVal">40</span></div>
      <input type="range" id="brightSlider" min="1" max="255" value="40"
        oninput="document.getElementById('brightVal').innerText=this.value"
        onchange="sendParam('bright', this.value)">
    </div>
    <div class="slider-group">
      <div class="slider-label"><span>Швидкість анімації (мс)</span><span id="speedVal">30</span></div>
      <input type="range" id="speedSlider" min="5" max="150" value="30"
        oninput="document.getElementById('speedVal').innerText=this.value"
        onchange="sendParam('speed', this.value)">
    </div>
    <div class="slider-group">
      <div class="slider-label"><span>Ширина вогника (пікселів)</span><span id="widthVal">5</span></div>
      <input type="range" id="widthSlider" min="1" max="40" value="5"
        oninput="document.getElementById('widthVal').innerText=this.value"
        onchange="sendParam('width', this.value)">
    </div>
  </div>

  <div class="section">
    <div class="title">Режим анімації</div>
    <div class="btn-group" id="modeButtons">
      <button class="btn" data-m="0" onclick="setMode(0)"><span>Суцільний колір</span>🎨</button>
      <button class="btn" data-m="1" onclick="setMode(1)"><span>Веселка</span>🌈</button>
      <button class="btn" data-m="2" onclick="setMode(2)"><span>Бігаючий вогник</span>🏃</button>
      <button class="btn" data-m="3" onclick="setMode(3)"><span>Дихання</span>🫧</button>
      <button class="btn" data-m="4" onclick="setMode(4)"><span>Вогонь</span>🔥</button>
      <button class="btn" data-m="5" onclick="setMode(5)"><span>Комета</span>☄️</button>
      <button class="btn" data-m="6" onclick="setMode(6)"><span>Мерехтіння</span>✨</button>
    </div>
  </div>

  <button class="reset-btn" onclick="doReset()">Скинути до заводських</button>
</div>

<script>
let curHex = "ff0000";

function sendParam(key, val){
  if(key==='color'||key==='bgcolor') val = val.replace('#','');
  fetch('/set?'+key+'='+val).catch(()=>{});
}

function setMode(m){
  sendParam('mode', m);
  highlightMode(m);
}
function highlightMode(m){
  document.querySelectorAll('#modeButtons .btn').forEach(b=>{
    b.classList.toggle('active', parseInt(b.dataset.m)===m);
  });
}

function doReset(){
  fetch('/reset').then(()=>location.reload()).catch(()=>location.reload());
}

const canvas = document.getElementById('wheelCanvas');
const ctx = canvas.getContext('2d');
const R = 82, CX = 85, CY = 85;
let curHue=0, curSat=1;

function drawWheel(){
  const img = ctx.createImageData(canvas.width, canvas.height);
  for(let y=0;y<canvas.height;y++){
    for(let x=0;x<canvas.width;x++){
      const dx=x-CX, dy=y-CY;
      const dist=Math.sqrt(dx*dx+dy*dy);
      const idx=(y*canvas.width+x)*4;
      if(dist<=R){
        let hue=(Math.atan2(dy,dx)*180/Math.PI+360)%360;
        let sat=Math.min(dist/R,1);
        const [r,g,b]=hsvToRgb(hue,sat,1);
        img.data[idx]=r; img.data[idx+1]=g; img.data[idx+2]=b; img.data[idx+3]=255;
      } else {
        img.data[idx+3]=0;
      }
    }
  }
  ctx.putImageData(img,0,0);
  drawMarker();
}

function drawMarker(){
  drawBaseIfNeeded();
  const rad = curHue*Math.PI/180;
  const dist = curSat*R;
  const mx = CX + Math.cos(rad)*dist;
  const my = CY + Math.sin(rad)*dist;
  ctx.beginPath();
  ctx.arc(mx,my,6,0,2*Math.PI);
  ctx.strokeStyle="#fff"; ctx.lineWidth=2; ctx.stroke();
}

let wheelBase = null;
function drawBaseIfNeeded(){
  if(!wheelBase){ wheelBase = ctx.getImageData(0,0,canvas.width,canvas.height); }
  else { ctx.putImageData(wheelBase,0,0); }
}

function hsvToRgb(h,s,v){
  let c=v*s, x=c*(1-Math.abs((h/60)%2-1)), m=v-c, r,g,b;
  if(h<60){r=c;g=x;b=0;} else if(h<120){r=x;g=c;b=0;} else if(h<180){r=0;g=c;b=x;}
  else if(h<240){r=0;g=x;b=c;} else if(h<300){r=x;g=0;b=c;} else {r=c;g=0;b=x;}
  return [Math.round((r+m)*255),Math.round((g+m)*255),Math.round((b+m)*255)];
}
function rgbToHex(r,g,b){
  return ((1<<24)+(r<<16)+(g<<8)+b).toString(16).slice(1);
}

let dragging=false, sendTimer=null;
function pickAt(clientX, clientY){
  const rect = canvas.getBoundingClientRect();
  const x = (clientX-rect.left) * (canvas.width/rect.width);
  const y = (clientY-rect.top) * (canvas.height/rect.height);
  const dx=x-CX, dy=y-CY;
  let dist=Math.sqrt(dx*dx+dy*dy);
  if(dist>R) dist=R;
  curHue=(Math.atan2(dy,dx)*180/Math.PI+360)%360;
  curSat=dist/R;
  drawMarker();
  applyColor();
}
function applyColor(){
  const val = document.getElementById('valSlider').value/100;
  const [r,g,b]=hsvToRgb(curHue,curSat,val);
  curHex = rgbToHex(r,g,b);
  document.getElementById('swatch').style.background = '#'+curHex;
  if(sendTimer) clearTimeout(sendTimer);
  sendTimer = setTimeout(()=>sendParam('color', curHex), 60);
}
function onValChange(){ applyColor(); }

const bgCanvas = document.getElementById('bgWheelCanvas');
const bgCtx = bgCanvas.getContext('2d');
const BG_R = 82, BG_CX = 85, BG_CY = 85;
let bgHue=0, bgSat=0, bgHex='000000', bgWheelBase=null, bgDragging=false, bgSendTimer=null;

function drawBgWheel(){
  const img = bgCtx.createImageData(bgCanvas.width, bgCanvas.height);
  for(let y=0;y<bgCanvas.height;y++){
    for(let x=0;x<bgCanvas.width;x++){
      const dx=x-BG_CX, dy=y-BG_CY, dist=Math.sqrt(dx*dx+dy*dy);
      const idx=(y*bgCanvas.width+x)*4;
      if(dist<=BG_R){
        const hue=(Math.atan2(dy,dx)*180/Math.PI+360)%360;
        const sat=Math.min(dist/BG_R,1);
        const [r,g,b]=hsvToRgb(hue,sat,1);
        img.data[idx]=r; img.data[idx+1]=g; img.data[idx+2]=b; img.data[idx+3]=255;
      } else img.data[idx+3]=0;
    }
  }
  bgCtx.putImageData(img,0,0);
  drawBgMarker();
}
function drawBgMarker(){
  if(!bgWheelBase) bgWheelBase=bgCtx.getImageData(0,0,bgCanvas.width,bgCanvas.height);
  else bgCtx.putImageData(bgWheelBase,0,0);
  const rad=bgHue*Math.PI/180, dist=bgSat*BG_R;
  bgCtx.beginPath(); bgCtx.arc(BG_CX+Math.cos(rad)*dist,BG_CY+Math.sin(rad)*dist,6,0,2*Math.PI);
  bgCtx.strokeStyle='#fff'; bgCtx.lineWidth=2; bgCtx.stroke();
}
function pickBgAt(clientX,clientY){
  const rect=bgCanvas.getBoundingClientRect();
  const x=(clientX-rect.left)*(bgCanvas.width/rect.width);
  const y=(clientY-rect.top)*(bgCanvas.height/rect.height);
  const dx=x-BG_CX, dy=y-BG_CY;
  const dist=Math.min(Math.sqrt(dx*dx+dy*dy),BG_R);
  bgHue=(Math.atan2(dy,dx)*180/Math.PI+360)%360;
  bgSat=dist/BG_R;
  drawBgMarker(); applyBgColor();
}
function applyBgColor(){
  const val=document.getElementById('bgValSlider').value/100;
  const [r,g,b]=hsvToRgb(bgHue,bgSat,val);
  bgHex=rgbToHex(r,g,b);
  document.getElementById('bgSwatch').style.background='#'+bgHex;
  document.getElementById('bgPicker').value='#'+bgHex;
  if(bgSendTimer) clearTimeout(bgSendTimer);
  bgSendTimer=setTimeout(()=>sendParam('bgcolor',bgHex),60);
}
function onBgValChange(){applyBgColor();}
function syncBgWheelFromHex(hex){
  bgHex=hex.replace('#','');
  const [h,s,v]=hexToHsv(bgHex);
  bgHue=h; bgSat=s;
  document.getElementById('bgValSlider').value=Math.round(v*100);
  document.getElementById('bgPicker').value='#'+bgHex;
  document.getElementById('bgSwatch').style.background='#'+bgHex;
  drawBgMarker();
}
function syncBgFromPicker(value){
  syncBgWheelFromHex(value);
  sendParam('bgcolor',value);
}

bgCanvas.addEventListener('mousedown',e=>{bgDragging=true;pickBgAt(e.clientX,e.clientY);});
window.addEventListener('mousemove',e=>{if(bgDragging)pickBgAt(e.clientX,e.clientY);});
window.addEventListener('mouseup',()=>bgDragging=false);
bgCanvas.addEventListener('touchstart',e=>{bgDragging=true;const t=e.touches[0];pickBgAt(t.clientX,t.clientY);});
bgCanvas.addEventListener('touchmove',e=>{if(bgDragging){const t=e.touches[0];pickBgAt(t.clientX,t.clientY);e.preventDefault();}},{passive:false});
window.addEventListener('touchend',()=>bgDragging=false);

canvas.addEventListener('mousedown', e=>{dragging=true; pickAt(e.clientX,e.clientY);});
window.addEventListener('mousemove', e=>{if(dragging) pickAt(e.clientX,e.clientY);});
window.addEventListener('mouseup', ()=>dragging=false);
canvas.addEventListener('touchstart', e=>{dragging=true; const t=e.touches[0]; pickAt(t.clientX,t.clientY);});
canvas.addEventListener('touchmove', e=>{if(dragging){const t=e.touches[0]; pickAt(t.clientX,t.clientY); e.preventDefault();}}, {passive:false});
window.addEventListener('touchend', ()=>dragging=false);

const presetColors = ['ff0000','ff8c00','ffe600','00ff2f','00e6e6','1a5cff','a800ff','ff00c8','ffffff'];
const presetsWrap = document.getElementById('presets');
presetColors.forEach(c=>{
  const d=document.createElement('div');
  d.className='preset'; d.style.background='#'+c;
  d.onclick=()=>{ curHex=c; sendParam('color', c); syncWheelFromHex(c); document.getElementById('swatch').style.background='#'+c; };
  presetsWrap.appendChild(d);
});

function hexToHsv(hex){
  const r=parseInt(hex.substr(0,2),16)/255, g=parseInt(hex.substr(2,2),16)/255, b=parseInt(hex.substr(4,2),16)/255;
  const max=Math.max(r,g,b), min=Math.min(r,g,b), d=max-min;
  let h=0;
  if(d!==0){
    if(max===r) h=((g-b)/d)%6;
    else if(max===g) h=(b-r)/d+2;
    else h=(r-g)/d+4;
    h*=60; if(h<0)h+=360;
  }
  const s = max===0?0:d/max;
  return [h,s,max];
}
function syncWheelFromHex(hex){
  const [h,s,v]=hexToHsv(hex);
  curHue=h; curSat=s;
  document.getElementById('valSlider').value = Math.round(v*100);
  drawMarker();
}

function initInterface(){
  drawWheel();
  drawBgWheel();
  fetch('/state').then(r=>r.json()).then(st=>{
    document.getElementById('powerToggle').checked = st.power;
    syncBgWheelFromHex(st.bgcolor);
    document.getElementById('brightSlider').value = st.brightness;
    document.getElementById('brightVal').innerText = st.brightness;
    document.getElementById('speedSlider').value = st.speed;
    document.getElementById('speedVal').innerText = st.speed;
    document.getElementById('widthSlider').value = st.width;
    document.getElementById('widthVal').innerText = st.width;
    curHex = st.color;
    syncWheelFromHex(st.color);
    document.getElementById('swatch').style.background = '#'+st.color;
    highlightMode(st.mode);
  }).catch(()=>{
    syncWheelFromHex(curHex);
    document.getElementById('swatch').style.background = '#'+curHex;
    syncBgWheelFromHex(bgHex);
    highlightMode(0);
  });
}

window.addEventListener('load', ()=>{
  setTimeout(()=>{
    initInterface();
    const dot = document.getElementById('revealDot');
    dot.classList.add('show');
    setTimeout(()=>{
      document.getElementById('app').classList.add('reveal');
      dot.classList.add('hide');
      const overlay = document.getElementById('introOverlay');
      overlay.style.opacity = '0';
      setTimeout(()=>{ overlay.style.display='none'; dot.remove(); }, 500);
    }, 400);
  }, 1000);
});
</script>
</body>
</html>
)rawliteral";
