// 3dsweb: Luma+画面共有&操作の中継Worker
// 3DS(Luma+) --HTTP--> このWorker <--HTTPS-- ブラウザ / Muse
// パスワードなし(洋平確認済み)。共有ONの間だけ3DSがフレームを送る。
//
// API:
//   GET  /              操作ページ(日本語、キーボード/Joy-Con/タッチ対応)
//   GET  /api/stream    MJPEGストリーム(両画面 400x480)
//   GET  /api/frame.jpg 最新フレームJPEG(Muse用)
//   GET  /api/status    {online,lastFrameAgoMs,frames}
//   POST /api/input     {b,cx,cy,tx,ty} 状態送信 / {press:"A",ms:200} 単発押し
//   POST /api/frame     3DSからのJPEG。応答JSONが現在の入力状態
// ボタンマスク b: A=1 B=2 SELECT=4 START=8 右=16 左=32 上=64 下=128
//                 R=256 L=512 X=1024 Y=2048 HOME=65536
// cx,cy: スライドパッド -100..100 / tx,ty: タッチ座標(-1でなし)

const PAGE = `<!doctype html><html lang="ja"><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1,user-scalable=no">
<title>3DS 画面共有</title>
<style>
*{box-sizing:border-box}
body{font-family:sans-serif;background:#14161c;color:#eee;margin:0;text-align:center;padding:8px}
h1{font-size:17px;margin:4px}
#st{color:#9cf;font-size:13px;min-height:1.3em;margin-bottom:6px}
#console{width:min(98vw,780px);margin:0 auto;filter:drop-shadow(0 10px 24px rgba(0,0,0,.6))}
.lid{background:linear-gradient(160deg,#3a3f4a,#23262e 60%,#1b1e24);border:2px solid #4a505e;border-bottom:none;border-radius:22px 22px 6px 6px;padding:14px 12px 10px;position:relative}
.cam{width:10px;height:10px;border-radius:50%;background:#0a0c10;border:2px solid #555c6a;margin:0 auto 8px}
#topWrap{width:min(88%,560px);margin:0 auto;background:#000;border:6px solid #101216;border-radius:6px;overflow:hidden}
#topCv{display:block;width:100%;aspect-ratio:400/240;image-rendering:pixelated}
.hinge{height:16px;background:linear-gradient(#454b58,#22252c);border-left:2px solid #4a505e;border-right:2px solid #4a505e;position:relative}
.hinge:before,.hinge:after{content:"";position:absolute;top:2px;width:70px;height:12px;border-radius:6px;background:#31363f}
.hinge:before{left:24px}.hinge:after{right:24px}
.base{background:linear-gradient(170deg,#343945,#22252c 55%,#1a1d23);border:2px solid #4a505e;border-top:none;border-radius:6px 6px 22px 22px;padding:12px 10px 14px;display:grid;grid-template-columns:1fr auto 1fr;gap:6px;align-items:start;position:relative}
#botWrap{background:#000;border:5px solid #101216;border-radius:5px;overflow:hidden;width:min(46vw,340px)}
#botCv{display:block;width:100%;aspect-ratio:320/240;image-rendering:pixelated;touch-action:none}
.ctl{display:flex;flex-direction:column;align-items:center;gap:14px;padding-top:6px}
.shoulder{display:flex;gap:8px}
button{font-family:sans-serif;color:#eee;background:linear-gradient(#4b515e,#2c3038);border:1px solid #5b6270;box-shadow:0 3px 0 #14161a;touch-action:none;user-select:none;-webkit-user-select:none;cursor:pointer}
button.on{background:#36c;transform:translateY(2px);box-shadow:0 1px 0 #14161a}
.shoulder button{border-radius:12px 12px 6px 6px;padding:8px 18px;font-size:14px;font-weight:bold}
#stickBase{width:104px;height:104px;border-radius:50%;background:radial-gradient(circle at 50% 42%,#3d434f,#22252c 70%);border:2px solid #111318;box-shadow:inset 0 4px 10px rgba(0,0,0,.7);position:relative;touch-action:none}
#stickKnob{width:62px;height:62px;border-radius:50%;background:radial-gradient(circle at 42% 35%,#5a616e,#333842 65%,#262a31);border:1px solid #14161a;position:absolute;left:50%;top:50%;transform:translate(-50%,-50%);box-shadow:0 4px 8px rgba(0,0,0,.55);pointer-events:none}
#stickKnob:after{content:"";position:absolute;inset:16px;border-radius:50%;background:radial-gradient(circle at 45% 40%,#454b57,#2b2f37)}
.dpad{position:relative;width:108px;height:108px}
.dpad button{position:absolute;width:36px;height:36px;font-size:14px;padding:0}
.dpad .du{left:36px;top:0;border-radius:7px 7px 0 0}
.dpad .dd{left:36px;bottom:0;border-radius:0 0 7px 7px}
.dpad .dl{left:0;top:36px;border-radius:7px 0 0 7px}
.dpad .dr{right:0;top:36px;border-radius:0 7px 7px 0}
.dpad .dc{position:absolute;left:36px;top:36px;width:36px;height:36px;background:#2c3038}
.abxy{position:relative;width:128px;height:128px}
.abxy button{position:absolute;width:44px;height:44px;border-radius:50%;font-size:16px;font-weight:bold;padding:0}
.abxy .bx{left:42px;top:0}.abxy .ba{right:0;top:42px}
.abxy .bb{left:42px;bottom:0}.abxy .by{left:0;top:42px}
#cstick{width:44px;height:44px;border-radius:50%;background:radial-gradient(circle at 45% 38%,#565d69,#2e333c);border:1px solid #14161a;position:relative;touch-action:none}
#cstick:after{content:"C";position:absolute;inset:0;display:grid;place-items:center;font-size:12px;color:#c8cdd6}
.pills{display:flex;justify-content:center;gap:10px;margin-top:10px}
.pills button{border-radius:999px;padding:7px 16px;font-size:12px;font-weight:bold}
#recRow{margin:12px;display:flex;justify-content:center;gap:10px;align-items:center;flex-wrap:wrap}
#rec{border-radius:10px;padding:11px 18px;font-size:16px}
small{color:#9aa3b2;display:block;margin:6px;line-height:1.6}
.led{position:absolute;right:16px;bottom:10px;width:9px;height:9px;border-radius:50%;background:#3f6;box-shadow:0 0 8px #3f6}
@media(max-width:560px){#stickBase{width:82px;height:82px}#stickKnob{width:50px;height:50px}.dpad{width:90px;height:90px}.dpad button{width:30px;height:30px}.dpad .du{left:30px}.dpad .dd{left:30px}.dpad .dl{top:30px}.dpad .dr{top:30px}.dpad .dc{left:30px;top:30px;width:30px;height:30px}.abxy{width:106px;height:106px}.abxy button{width:38px;height:38px}.abxy .bx{left:34px}.abxy .ba{top:34px}.abxy .bb{left:34px}.abxy .by{top:34px}.shoulder button{padding:7px 12px}}
</style></head><body>
<h1>3DS 画面共有</h1><div id="st">接続中…</div>
<img id="scr" src="/api/stream" alt="" style="display:none">
<div id="console">
 <div class="lid"><div class="cam"></div><div id="topWrap"><canvas id="topCv" width="400" height="240"></canvas></div></div>
 <div class="hinge"></div>
 <div class="base">
  <div class="ctl">
   <div class="shoulder"><button data-bit="512">L</button></div>
   <div id="stickBase"><div id="stickKnob"></div></div>
   <div class="dpad"><button class="du" data-bit="64">▲</button><button class="dl" data-bit="32">◀</button><div class="dc"></div><button class="dr" data-bit="16">▶</button><button class="dd" data-bit="128">▼</button></div>
  </div>
  <div>
   <div id="botWrap"><canvas id="botCv" width="320" height="240"></canvas></div>
   <div class="pills"><button data-bit="4">SELECT</button><button data-bit="65536">HOME</button><button data-bit="8">START</button></div>
  </div>
  <div class="ctl">
   <div class="shoulder"><button data-bit="256">R</button></div>
   <div class="abxy"><button class="bx" data-bit="1024">X</button><button class="by" data-bit="2048">Y</button><button class="ba" data-bit="1">A</button><button class="bb" data-bit="2">B</button></div>
   <div id="cstick" title="Cスティック(スライドパッドとして動きます)"></div>
  </div>
  <div class="led"></div>
 </div>
</div>
<div id="recRow"><button id="snd">音声ON</button><button id="rec">● 録画開始</button><span id="recst"></span></div>
<small>仮想スライドパッドをドラッグで操作。下画面タップでタッチ。キーボード: A/B/X/Y/L/Rキー=同名ボタン、矢印=十字キー、Q/W/S/D=スライドパッド、Enter=START、Backspace=SELECT、H=HOME<br>
Joy-Con/コントローラーも使えます(右=A、下=B、上=X、左=Y)。3DS本体の入力も同時に効きます。録画はブラウザ側で高画質保存できます。</small>
<script>
const BITS={A:1,B:2,SELECT:4,START:8,DRIGHT:16,DLEFT:32,DUP:64,DDOWN:128,R:256,L:512,X:1024,Y:2048,HOME:65536};
let state={b:0,cx:0,cy:0,tx:-1,ty:-1};
let lastSent="";
async function send(){
  const s=JSON.stringify(state);
  if(s===lastSent)return; lastSent=s;
  try{await fetch("/api/input",{method:"POST",headers:{"Content-Type":"application/json"},body:s});}catch(e){}
}
setInterval(send,120);
const scr=document.getElementById("scr");
const topCtx=document.getElementById("topCv").getContext("2d");
const botCtx=document.getElementById("botCv").getContext("2d");
topCtx.imageSmoothingEnabled=false;botCtx.imageSmoothingEnabled=false;
setInterval(()=>{try{topCtx.drawImage(scr,0,0,400,240,0,0,400,240);botCtx.drawImage(scr,40,240,320,240,0,0,320,240);}catch(e){}},66);
for(const el of document.querySelectorAll("button[data-bit]")){
  const bit=+el.dataset.bit;
  const on=e=>{e.preventDefault();state.b|=bit;el.classList.add("on");send();};
  const off=e=>{e.preventDefault();state.b&=~bit;el.classList.remove("on");send();};
  el.addEventListener("pointerdown",on);el.addEventListener("pointerup",off);
  el.addEventListener("pointerleave",off);el.addEventListener("pointercancel",off);
}
// 仮想スライドパッド + Cスティック
function makeStick(base,knob){
  let active=null;
  const move=e=>{
    const r=base.getBoundingClientRect();
    let dx=(e.clientX-(r.left+r.width/2))/(r.width/2);
    let dy=(e.clientY-(r.top+r.height/2))/(r.height/2);
    const len=Math.hypot(dx,dy);
    if(len>1){dx/=len;dy/=len;}
    state.cx=Math.round(dx*100);state.cy=Math.round(-dy*100);
    if(knob)knob.style.transform="translate(calc(-50% + "+(dx*r.width*0.28)+"px),calc(-50% + "+(dy*r.height*0.28)+"px))";
    send();
  };
  const end=e=>{if(active!==e.pointerId)return;active=null;state.cx=0;state.cy=0;
    if(knob)knob.style.transform="translate(-50%,-50%)";send();};
  base.addEventListener("pointerdown",e=>{e.preventDefault();active=e.pointerId;base.setPointerCapture(e.pointerId);move(e);});
  base.addEventListener("pointermove",e=>{if(active===e.pointerId)move(e);});
  base.addEventListener("pointerup",end);base.addEventListener("pointercancel",end);
}
makeStick(document.getElementById("stickBase"),document.getElementById("stickKnob"));
makeStick(document.getElementById("cstick"),null);
const KEYMAP={KeyA:BITS.A,KeyB:BITS.B,KeyX:BITS.X,KeyY:BITS.Y,KeyL:BITS.L,KeyR:BITS.R,
 ArrowRight:BITS.DRIGHT,ArrowLeft:BITS.DLEFT,ArrowUp:BITS.DUP,ArrowDown:BITS.DDOWN,
 Enter:BITS.START,Backspace:BITS.SELECT,KeyH:BITS.HOME};
let wasd={};
addEventListener("keydown",e=>{
  if(KEYMAP[e.code]){state.b|=KEYMAP[e.code];send();e.preventDefault();}
  if(["KeyW","KeyS","KeyD","KeyQ"].includes(e.code)){wasd[e.code]=1;updWasd();}
});
addEventListener("keyup",e=>{
  if(KEYMAP[e.code]){state.b&=~KEYMAP[e.code];send();}
  if(wasd[e.code]){delete wasd[e.code];updWasd();}
});
function updWasd(){
  state.cx=(wasd.KeyD?100:0)-(wasd.KeyQ?100:0);
  state.cy=(wasd.KeyW?100:0)-(wasd.KeyS?100:0);
  send();
}
const botCv=document.getElementById("botCv");
function touchPos(e){
  const r=botCv.getBoundingClientRect();
  state.tx=Math.max(0,Math.min(319,Math.round((e.clientX-r.left)/r.width*320)));
  state.ty=Math.max(0,Math.min(239,Math.round((e.clientY-r.top)/r.height*240)));
  send();
}
botCv.addEventListener("pointerdown",e=>{botCv.setPointerCapture(e.pointerId);touchPos(e);});
botCv.addEventListener("pointermove",e=>{if(e.buttons)touchPos(e);});
for(const ev of ["pointerup","pointercancel"])botCv.addEventListener(ev,()=>{state.tx=-1;state.ty=-1;send();});
let padB=0;
setInterval(()=>{
  const gps=navigator.getGamepads?navigator.getGamepads():[];
  let b=0,cx=0,cy=0,found=false;
  for(const g of gps){if(!g)continue;found=true;
    const m=[[1,BITS.A],[0,BITS.B],[3,BITS.X],[2,BITS.Y],[4,BITS.L],[5,BITS.R],
      [8,BITS.SELECT],[9,BITS.START],[12,BITS.DUP],[13,BITS.DDOWN],[14,BITS.DLEFT],[15,BITS.DRIGHT],[16,BITS.HOME]];
    for(const [i,bit] of m)if(g.buttons[i]&&g.buttons[i].pressed)b|=bit;
    const ax=g.axes[0]||0,ay=g.axes[1]||0;
    if(Math.abs(ax)>0.15)cx=Math.round(ax*100);
    if(Math.abs(ay)>0.15)cy=Math.round(-ay*100);
  }
  if(found&&(b!==padB||cx!==state.cx||cy!==state.cy)){
    state.b=(state.b&~padB)|b;padB=b;
    if(cx||cy||state.cx||state.cy){state.cx=cx;state.cy=cy;}
    send();
  }
},50);
let recorder=null,recChunks=[],recTimer=null,recStart=0,recExt="webm";
const recBtn=document.getElementById("rec"),recSt=document.getElementById("recst");
recBtn.addEventListener("click",()=>{
  if(recorder&&recorder.state==="recording"){recorder.stop();return;}
  if(!window.MediaRecorder){recSt.textContent="このブラウザは録画に対応していません";return;}
  const cv=document.createElement("canvas");cv.width=800;cv.height=960;
  const cx2=cv.getContext("2d");cx2.imageSmoothingEnabled=false;
  const draw=()=>{try{cx2.drawImage(scr,0,0,800,960);}catch(e){}};
  draw();
  const types=[["video/mp4;codecs=avc1.640028,mp4a.40.2","mp4"],["video/mp4","mp4"],
    ["video/webm;codecs=vp9","webm"],["video/webm;codecs=vp8","webm"],["video/webm","webm"]];
  let mime="";
  for(const [t,ext] of types){if(MediaRecorder.isTypeSupported(t)){mime=t;recExt=ext;break;}}
  try{
    const stream=cv.captureStream(15);
    if(recDest)for(const tr of recDest.stream.getAudioTracks())stream.addTrack(tr);
    recorder=new MediaRecorder(stream,
      {mimeType:mime||undefined,videoBitsPerSecond:12000000});
  }catch(e){recSt.textContent="録画を開始できません: "+e;return;}
  recChunks=[];
  recorder.ondataavailable=e=>{if(e.data.size)recChunks.push(e.data);};
  recorder.onstop=()=>{
    clearInterval(recTimer);
    const blob=new Blob(recChunks,{type:mime||"video/webm"});
    const a=document.createElement("a");
    const d=new Date(),pad=n=>String(n).padStart(2,"0");
    a.href=URL.createObjectURL(blob);
    a.download="3ds_"+d.getFullYear()+pad(d.getMonth()+1)+pad(d.getDate())+"_"+
      pad(d.getHours())+pad(d.getMinutes())+pad(d.getSeconds())+"."+recExt;
    a.textContent="録画を保存 ("+(blob.size/1048576).toFixed(1)+"MB)";
    a.style.cssText="color:#9cf;font-size:18px";
    recSt.textContent="";recSt.appendChild(a);
    recBtn.textContent="● 録画開始";recBtn.classList.remove("on");
  };
  recorder.start(1000);
  recStart=Date.now();
  recTimer=setInterval(()=>{
    draw();
    const sec=Math.floor((Date.now()-recStart)/1000);
    recSt.textContent="録画中 "+Math.floor(sec/60)+":"+String(sec%60).padStart(2,"0");
  },50);
  recBtn.textContent="■ 録画停止";recBtn.classList.add("on");
});
// 音声: 3DSのDSP最終ミックス(32728HzステレオPCM)を中継から
// 取得してWebAudioで再生。録画にも同じ音を混ぜる。
let actx=null,audioSeq=0,audioNext=0,recDest=null;
const sndBtn=document.getElementById("snd");
async function initAudio(){
  if(actx){await actx.resume();return;}
  actx=new (window.AudioContext||window.webkitAudioContext)();
  recDest=actx.createMediaStreamDestination();
  audioNext=0;
  setInterval(pollAudio,250);
}
sndBtn.addEventListener("click",async()=>{await initAudio();sndBtn.textContent="音声ON中";sndBtn.classList.add("on");});
addEventListener("pointerdown",()=>{if(actx&&actx.state==="suspended")actx.resume();});
async function pollAudio(){
  if(!actx)return;
  try{
    const r=await fetch("/api/audio?since="+audioSeq);
    audioSeq=parseInt(r.headers.get("x-audio-seq")||audioSeq,10);
    const buf=await r.arrayBuffer();
    if(buf.byteLength<4)return;
    const pcm=new Int16Array(buf);
    const frames=pcm.length>>1;
    const ab=actx.createBuffer(2,frames,32728);
    for(let ch=0;ch<2;ch++){const d=ab.getChannelData(ch);
      for(let i=0;i<frames;i++)d[i]=pcm[i*2+ch]/32768;}
    const src=actx.createBufferSource();src.buffer=ab;
    src.connect(actx.destination);src.connect(recDest);
    const t=Math.max(actx.currentTime+0.08,audioNext);
    if(t>actx.currentTime+1.2){audioNext=actx.currentTime+0.08;}
    src.start(Math.max(actx.currentTime+0.08,audioNext));
    audioNext=Math.max(actx.currentTime+0.08,audioNext)+ab.duration;
  }catch(e){}
}
async function status(){
  try{const s=await(await fetch("/api/status")).json();
    document.getElementById("st").textContent=s.online?"共有中("+s.frames+"フレーム)":"3DSで L+X+十字キー下 を押して共有を開始してください";
  }catch(e){document.getElementById("st").textContent="中継に接続できません";}
}
setInterval(status,2000);status();
</script></body></html>`;

const NEUTRAL = { b: 0, cx: 0, cy: 0, tx: -1, ty: -1 };
const PRESS_BITS = { A:1,B:2,SELECT:4,START:8,DRIGHT:16,DLEFT:32,DUP:64,DDOWN:128,R:256,L:512,X:1024,Y:2048,HOME:65536 };

export class Relay {
  constructor() {
    this.frame = null;        // ArrayBuffer JPEG
    this.frameAt = 0;
    this.frames = 0;
    this.input = { ...NEUTRAL };
    this.inputAt = 0;
    this.pressUntil = 0;
    this.pressBits = 0;
    this.subs = new Set();    // stream controllers
    this.audio = [];          // {seq, buf} PCM chunks (32728Hz stereo s16)
    this.audioSeq = 0;
  }
  currentInput(now) {
    let inp = (now - this.inputAt < 2000) ? { ...this.input } : { ...NEUTRAL };
    if (now < this.pressUntil) inp.b |= this.pressBits;
    return inp;
  }
  async fetch(request) {
    const url = new URL(request.url);
    const path = url.pathname;
    const now = Date.now();
    if (path === "/api/frame" && request.method === "POST") {
      const bufAll = await request.arrayBuffer();
      const audioBytes = Math.min(bufAll.byteLength,
        parseInt(request.headers.get("x-audio-bytes") || "0", 10) || 0);
      const buf = bufAll.slice(0, bufAll.byteLength - audioBytes);
      if (audioBytes > 0) {
        this.audio.push({ seq: ++this.audioSeq,
          buf: bufAll.slice(bufAll.byteLength - audioBytes), at: now });
        while (this.audio.length > 40) this.audio.shift();
      }
      if (buf.byteLength > 0 && buf.byteLength < 512 * 1024) {
        this.frame = buf; this.frameAt = now; this.frames++;
        const head = new TextEncoder().encode(
          `--frame\r\nContent-Type: image/jpeg\r\nContent-Length: ${buf.byteLength}\r\n\r\n`);
        const tail = new TextEncoder().encode("\r\n");
        for (const c of [...this.subs]) {
          try { c.enqueue(head); c.enqueue(new Uint8Array(buf)); c.enqueue(tail); }
          catch (e) { this.subs.delete(c); }
        }
      }
      return Response.json(this.currentInput(now));
    }
    if (path === "/api/input" && request.method === "POST") {
      let j = {};
      try { j = await request.json(); } catch (e) {}
      if (j.press && PRESS_BITS[j.press]) {
        this.pressBits = PRESS_BITS[j.press];
        this.pressUntil = now + Math.min(5000, Math.max(50, j.ms || 200));
      } else {
        this.input = {
          b: (j.b | 0) & 0x1FFFF,
          cx: Math.max(-100, Math.min(100, j.cx | 0)),
          cy: Math.max(-100, Math.min(100, j.cy | 0)),
          tx: (j.tx == null ? -1 : j.tx | 0),
          ty: (j.ty == null ? -1 : j.ty | 0),
        };
        this.inputAt = now;
      }
      return Response.json({ ok: true });
    }
    if (path === "/api/stream") {
      let ctrl;
      const stream = new ReadableStream({
        start: (c) => {
          ctrl = c; this.subs.add(c);
          if (this.frame) {
            const head = new TextEncoder().encode(
              `--frame\r\nContent-Type: image/jpeg\r\nContent-Length: ${this.frame.byteLength}\r\n\r\n`);
            try { c.enqueue(head); c.enqueue(new Uint8Array(this.frame)); c.enqueue(new TextEncoder().encode("\r\n")); } catch (e) {}
          }
        },
        cancel: () => { this.subs.delete(ctrl); },
      });
      return new Response(stream, { headers: {
        "Content-Type": "multipart/x-mixed-replace; boundary=frame",
        "Cache-Control": "no-store", "Access-Control-Allow-Origin": "*",
      }});
    }
    if (path === "/api/frame.jpg") {
      if (!this.frame) return new Response("no frame", { status: 404 });
      return new Response(this.frame, { headers: {
        "Content-Type": "image/jpeg", "Cache-Control": "no-store",
        "Access-Control-Allow-Origin": "*",
      }});
    }
    if (path === "/api/audio") {
      const since = parseInt(url.searchParams.get("since") || "0", 10) || 0;
      const chunks = this.audio.filter(c => c.seq > since && now - c.at < 10000);
      const total = chunks.reduce((a, c) => a + c.buf.byteLength, 0);
      const out = new Uint8Array(total);
      let off = 0;
      for (const c of chunks) { out.set(new Uint8Array(c.buf), off); off += c.buf.byteLength; }
      return new Response(out, { headers: {
        "Content-Type": "application/octet-stream", "Cache-Control": "no-store",
        "X-Audio-Seq": String(this.audioSeq), "X-Audio-Rate": "32728",
        "Access-Control-Allow-Origin": "*",
      }});
    }
    if (path === "/api/status") {
      return Response.json({
        online: now - this.frameAt < 3000,
        lastFrameAgoMs: this.frameAt ? now - this.frameAt : null,
        frames: this.frames,
      }, { headers: { "Access-Control-Allow-Origin": "*" } });
    }
    return new Response("not found", { status: 404 });
  }
}

export default {
  async fetch(request, env) {
    const url = new URL(request.url);
    if (url.pathname === "/" || url.pathname === "/index.html") {
      return new Response(PAGE, { headers: {
        "Content-Type": "text/html; charset=utf-8", "Cache-Control": "no-store",
      }});
    }
    const id = env.RELAY.idFromName("main");
    return env.RELAY.get(id).fetch(request);
  },
};
