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
body{font-family:sans-serif;background:#111;color:#eee;margin:0;text-align:center}
h1{font-size:18px;margin:8px}
#st{color:#9cf;font-size:14px;min-height:1.4em}
#wrap{position:relative;display:inline-block;max-width:96vw}
#scr{width:min(96vw,520px);image-rendering:pixelated;background:#000;border-radius:8px;touch-action:none}
.pad{display:flex;justify-content:center;gap:6px;flex-wrap:wrap;margin:8px}
button{font-size:17px;padding:12px 16px;border-radius:10px;border:1px solid #555;background:#222;color:#eee;touch-action:none;user-select:none;-webkit-user-select:none}
button.on{background:#36c}
small{color:#aaa;display:block;margin:6px;line-height:1.6}
</style></head><body>
<h1>3DS 画面共有</h1><div id="st">接続中…</div>
<div id="wrap"><img id="scr" src="/api/stream" alt="3DS画面"></div>
<div class="pad"><button id="rec">● 録画開始</button><span id="recst"></span></div>
<div class="pad" id="btns"></div>
<small>キーボード: A/B/X/Y/L/Rキー=同名ボタン、矢印=十字キー、WASD=スライドパッド、Enter=START、Backspace=SELECT、H=HOME<br>
Joy-Con/コントローラー: そのまま使えます(右=A、下=B、上=X、左=Y)。下画面をタップでタッチ。3DS本体の入力も同時に効きます。録画はこのブラウザ側で高画質エンコードして保存できます(端末録画も従来通り使えます)。</small>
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
const btns=document.getElementById("btns");
for(const name of ["L","R","上","下","左","右","A","B","X","Y","SELECT","START","HOME"]){
  const bit={上:BITS.DUP,下:BITS.DDOWN,左:BITS.DLEFT,右:BITS.DRIGHT}[name]||BITS[name];
  const el=document.createElement("button");el.textContent=name;
  const on=e=>{e.preventDefault();state.b|=bit;el.classList.add("on");send();};
  const off=e=>{e.preventDefault();state.b&=~bit;el.classList.remove("on");send();};
  el.addEventListener("pointerdown",on);el.addEventListener("pointerup",off);
  el.addEventListener("pointerleave",off);el.addEventListener("pointercancel",off);
  btns.appendChild(el);
}
const KEYMAP={KeyA:BITS.A,KeyB:BITS.B,KeyX:BITS.X,KeyY:BITS.Y,KeyL:BITS.L,KeyR:BITS.R,
 ArrowRight:BITS.DRIGHT,ArrowLeft:BITS.DLEFT,ArrowUp:BITS.DUP,ArrowDown:BITS.DDOWN,
 Enter:BITS.START,Backspace:BITS.SELECT,KeyH:BITS.HOME};
const WASD={KeyW:[0,100],KeyS:[0,-100],KeyA2:0};
let wasd={};
addEventListener("keydown",e=>{
  if(KEYMAP[e.code]){state.b|=KEYMAP[e.code];send();e.preventDefault();}
  if("KeyW KeyS KeyD".includes(e.code)||e.code==="KeyQ"){wasd[e.code]=1;updWasd();}
});
addEventListener("keyup",e=>{
  if(KEYMAP[e.code]){state.b&=~KEYMAP[e.code];send();}
  if(wasd[e.code]){delete wasd[e.code];updWasd();}
});
function updWasd(){
  // AキーはAボタン用なのでスライドパッド左はQ
  state.cx=(wasd.KeyD?100:0)-(wasd.KeyQ?100:0);
  state.cy=(wasd.KeyW?100:0)-(wasd.KeyS?100:0);
  send();
}
const scr=document.getElementById("scr");
function touchPos(e){
  const r=scr.getBoundingClientRect();
  const x=(e.clientX-r.left)/r.width*400, y=(e.clientY-r.top)/r.height*480;
  if(y>=240&&x>=40&&x<360){state.tx=Math.round(x-40);state.ty=Math.round(y-240);}
  else{state.tx=-1;state.ty=-1;}
  send();
}
scr.addEventListener("pointerdown",e=>{scr.setPointerCapture(e.pointerId);touchPos(e);});
scr.addEventListener("pointermove",e=>{if(e.buttons)touchPos(e);});
for(const ev of ["pointerup","pointercancel"])scr.addEventListener(ev,()=>{state.tx=-1;state.ty=-1;send();});
// Joy-Con / ゲームパッド(標準マッピング、任天堂配置: 右=A 下=B 上=X 左=Y)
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

// Web録画: 表示中の画面を2倍(800x960)に拡大してブラウザ側で
// 高ビットレートエンコード。3DS側の処理は増えない。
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
    recorder=new MediaRecorder(cv.captureStream(15),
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
      const buf = await request.arrayBuffer();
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
