// Webブラウザ (LumaBrowser) for Luma+
// Chromeそのもの(Chromium/Blink/V8)は3DSのメモリ・CPUでは動作しないため、
// 可能な最良として軽量テキスト描画ブラウザを実装する。
// 広告ブロックは拡張機能としてネイティブ内蔵(AdGuard互換の考え方で
// 広告/トラッカードメイン遮断+スクリプト/iframe除去。自作フィルタ)。
// 操作: X=URL入力 Y=検索 A=リンクを開く B=戻る L/R=リンク選択
//       十字上下/スライドパッド=スクロール SELECT=拡張機能 START=終了
// ライセンス: GPL-3.0-or-later
#define _GNU_SOURCE
#include <3ds.h>
#include <citro2d.h>
#include <curl/curl.h>
#include <ctype.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <malloc.h>

#define VERSION "1.0.1"
#define MAX_PAGE (4*1024*1024)
#define MAX_LINES 4000
#define MAX_LINKS 256
#define LINE_LEN 160

static C3D_RenderTarget *top, *bottom;
static C2D_Font font;
static C2D_TextBuf textBuf;
static bool darkMode = true, adBlock = true, stripScript = true;
static int blockedCount = 0;
static char curUrl[1024] = "about:home";
static char pageTitle[256] = "ホーム";
static char statusLine[256] = "";
static char (*lines)[LINE_LEN];
static int lineCount = 0, scroll = 0;
static char links[MAX_LINKS][1024];
static char linkText[MAX_LINKS][128];
static int linkCount = 0, linkSel = 0;
static char history[32][1024]; static int histCount = 0;
static bool netReady = false, netFailed = false;
static u32 *socBuffer = NULL;
static bool ensure_net(void){
 if(netReady)return true;
 if(netFailed)return false;
 socBuffer=(u32*)memalign(0x1000,0x100000);
 if(!socBuffer||R_FAILED(socInit(socBuffer,0x100000))){netFailed=true;return false;}
 if(curl_global_init(CURL_GLOBAL_DEFAULT)!=CURLE_OK){netFailed=true;return false;}
 netReady=true; return true;
}

static const char *AD_DOMAINS[] = {
 "doubleclick.net","googlesyndication.com","googleadservices.com","google-analytics.com",
 "googletagmanager.com","adservice.google.com","ads.yahoo.com","adnxs.com","adsrvr.org",
 "amazon-adsystem.com","scorecardresearch.com","quantserve.com","outbrain.com","taboola.com",
 "criteo.com","criteo.net","smartadserver.com","rubiconproject.com","pubmatic.com",
 "openx.net","casalemedia.com","advertising.com","adform.net","moatads.com","adsafeprotected.com",
 "facebook.net","connect.facebook.net","hotjar.com","mixpanel.com","segment.io","amplitude.com",
 "fullstory.com","clarity.ms","mc.yandex.ru","ads.twitter.com","analytics.twitter.com",
 "snap.licdn.com","bat.bing.com","ads.linkedin.com","ct.pinterest.com",
 "adroll.com","bidswitch.net","contextweb.com","lijit.com","sharethrough.com","teads.tv",
 "yieldmo.com","gumgum.com","triplelift.com","indexww.com","appnexus.com","media.net",
 "mgid.com","revcontent.com","zergnet.com","popads.net","propellerads.com","exoclick.com",
 "juicyads.com","trafficjunky.net","adsterra.com","hilltopads.net","onclickads.net",
 "googletagservices.com","imasdk.googleapis.com","pagead2.googlesyndication.com",
 "tpc.googlesyndication.com","partner.googleadservices.com","ad.doubleclick.net",
 NULL
};

static void draw_text(float x,float y,float s,u32 c,const char *str){
 if(!str||!str[0])return; C2D_Text t; C2D_TextFontParse(&t,font,textBuf,str);
 C2D_TextOptimize(&t); C2D_DrawText(&t,C2D_WithColor,x,y,0.5f,s,s,c);
}
static u32 colBg(void){return darkMode?C2D_Color32(0x14,0x1B,0x2E,0xFF):C2D_Color32(0xF5,0xF7,0xFA,0xFF);}
static u32 colText(void){return darkMode?C2D_Color32(0xFF,0xFF,0xFF,0xFF):C2D_Color32(0x1D,0x2A,0x47,0xFF);}
static u32 colGray(void){return darkMode?C2D_Color32(0xAA,0xBB,0xCC,0xFF):C2D_Color32(0x55,0x66,0x77,0xFF);}
#define COL_HEAD C2D_Color32(0x1D,0x2A,0x47,0xFF)
#define COL_ACCENT C2D_Color32(0x7F,0xC8,0xFF,0xFF)
#define COL_GREEN C2D_Color32(0x8A,0xE8,0x9A,0xFF)

static void draw(void){
 C2D_TextBufClear(textBuf);
 C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
 C2D_TargetClear(top,colBg()); C2D_SceneBegin(top);
 C2D_DrawRectSolid(0,0,0,400,30,COL_HEAD);
 draw_text(10,5,0.55f,C2D_Color32(255,255,255,255),"Webブラウザ");
 draw_text(110,7,0.42f,COL_ACCENT,curUrl);
 int y=38;
 for(int i=scroll;i<lineCount&&y<232;i++,y+=17)
   draw_text(10,y,0.5f,colText(),lines[i]);
 C2D_TargetClear(bottom,colBg()); C2D_SceneBegin(bottom);
 draw_text(10,6,0.55f,colText(),pageTitle);
 char buf[512];
 snprintf(buf,sizeof(buf),"広告ブロック:%s 遮断:%d件  リンク:%d/%d",
   adBlock?"ON":"OFF",blockedCount,linkCount?linkSel+1:0,linkCount);
 draw_text(10,34,0.48f,adBlock?COL_GREEN:colGray(),buf);
 if(linkCount){ snprintf(buf,sizeof(buf),"> %s",linkText[linkSel][0]?linkText[linkSel]:links[linkSel]);
   draw_text(10,58,0.48f,COL_ACCENT,buf); }
 draw_text(10,92,0.48f,colGray(),"X:URL  Y:検索  A:リンク  B:戻る");
 draw_text(10,114,0.48f,colGray(),"L/R:リンク選択  上下:スクロール");
 draw_text(10,136,0.48f,colGray(),"SELECT:拡張機能  START:終了");
 if(statusLine[0]) draw_text(10,170,0.48f,COL_ACCENT,statusLine);
 C3D_FrameEnd(0);
}
static void say(const char *fmt,...){va_list ap;va_start(ap,fmt);
 vsnprintf(statusLine,sizeof(statusLine),fmt,ap);va_end(ap);draw();}

static bool host_blocked(const char *url){
 if(!adBlock)return false;
 const char *p=strstr(url,"://"); p=p?p+3:url;
 char host[256]; size_t n=0;
 while(p[n]&&p[n]!='/'&&p[n]!=':'&&p[n]!='?'&&n<255){host[n]=tolower((unsigned char)p[n]);n++;}
 host[n]=0;
 for(int i=0;AD_DOMAINS[i];i++){
   size_t dl=strlen(AD_DOMAINS[i]),hl=strlen(host);
   if(hl>=dl&&strcmp(host+hl-dl,AD_DOMAINS[i])==0&&(hl==dl||host[hl-dl-1]=='.'))return true;
 }
 return false;
}

static void add_line(const char *s){
 while(*s){
   if(lineCount>=MAX_LINES)return;
   int w=0; const char *p=s;
   while(*p&&w<52){
     unsigned char c=*p; int len=(c<0x80)?1:(c<0xE0)?2:(c<0xF0)?3:4;
     w+=(len==1)?1:2; p+=len;
   }
   size_t n=p-s; if(n>=LINE_LEN)n=LINE_LEN-1;
   memcpy(lines[lineCount],s,n); lines[lineCount][n]=0; lineCount++;
   s=p; while(*s==' ')s++;
 }
}
static void decode_entities(char *s){
 char *r=s,*w=s;
 while(*r){
   if(!strncmp(r,"&amp;",5)){*w++='&';r+=5;}
   else if(!strncmp(r,"&lt;",4)){*w++='<';r+=4;}
   else if(!strncmp(r,"&gt;",4)){*w++='>';r+=4;}
   else if(!strncmp(r,"&quot;",6)){*w++='"';r+=6;}
   else if(!strncmp(r,"&#39;",5)){*w++='\'';r+=5;}
   else if(!strncmp(r,"&apos;",6)){*w++='\'';r+=6;}
   else if(!strncmp(r,"&nbsp;",6)){*w++=' ';r+=6;}
   else *w++=*r++;
 }
 *w=0;
}
static void resolve_url(const char *base,const char *href,char *out,size_t outsz){
 if(strstr(href,"://")){snprintf(out,outsz,"%s",href);return;}
 if(!strncmp(href,"//",2)){snprintf(out,outsz,"https:%s",href);return;}
 const char *host=strstr(base,"://");
 if(!host){snprintf(out,outsz,"%s",href);return;}
 host+=3; const char *slash=strchr(host,'/');
 if(href[0]=='/'){snprintf(out,outsz,"%.*s%s",(int)(slash?slash-base:(long)strlen(base)),base,href);return;}
 const char *last=slash?strrchr(base,'/'):NULL;
 if(last&&last>host)snprintf(out,outsz,"%.*s/%s",(int)(last-base),base,href);
 else snprintf(out,outsz,"%s/%s",base,href);
}
static bool tag_is(const char *p,const char *name){
 size_t n=strlen(name);
 return strncasecmp(p,name,n)==0&&(!isalnum((unsigned char)p[n]));
}
static void parse_html(const char *html,const char *base){
 lineCount=0;linkCount=0;linkSel=0;scroll=0;blockedCount=0;
 pageTitle[0]=0;
 const char *p=html; char text[4096]; size_t tn=0;
 bool inTitle=false;
 #define FLUSH() do{ if(tn){text[tn]=0;decode_entities(text); \
   char *s=text; while(*s==' ')s++; \
   if(*s)add_line(s); tn=0;} }while(0)
 long guard=0;
 while(*p&&guard++<8000000L){
   if(*p=='<'){
     const char *end=strchr(p,'>'); if(!end)break;
     const char *t=p+1; bool closing=(*t=='/'); if(closing)t++;
     if(tag_is(t,"title")){inTitle=!closing;FLUSH();}
     else if(!closing&&(tag_is(t,"script")||tag_is(t,"style")||tag_is(t,"iframe")||
             tag_is(t,"noscript")||tag_is(t,"svg"))){
       if(stripScript||tag_is(t,"iframe"))blockedCount++;
       char name[24]; int ni=0;
       while(t[ni]&&isalnum((unsigned char)t[ni])&&ni<20){name[ni]=tolower((unsigned char)t[ni]);ni++;}
       name[ni]=0;
       char closeTag[32]; snprintf(closeTag,sizeof(closeTag),"</%s",name);
       const char *c=strcasestr(end,closeTag);
       p=c?strchr(c,'>'):NULL; if(!p)break; p++; continue;
     }
     else if(!closing&&tag_is(t,"a ")){
       const char *h=strcasestr(p,"href=");
       if(h&&h<end&&linkCount<MAX_LINKS){
         h+=5; char q=*h; if(q=='"'||q=='\'')h++; else q=' ';
         char href[1024]; size_t hn=0;
         while(h[hn]&&h[hn]!=q&&h[hn]!='>'&&hn<1023){href[hn]=h[hn];hn++;}
         href[hn]=0; decode_entities(href);
         if(href[0]&&href[0]!='#'&&strncmp(href,"javascript:",11)&&strncmp(href,"mailto:",7)){
           char abs[1024]; resolve_url(base,href,abs,sizeof(abs));
           if(host_blocked(abs)){blockedCount++;}
           else{
             snprintf(links[linkCount],1024,"%s",abs);
             const char *lt=end+1; const char *le=strchr(lt,'<');
             size_t ln=le?(size_t)(le-lt):0; if(ln>100)ln=100;
             memcpy(linkText[linkCount],lt,ln); linkText[linkCount][ln]=0;
             decode_entities(linkText[linkCount]);
             linkCount++;
           }
         }
       }
     }
     else if(tag_is(t,"br")||tag_is(t,"p")||tag_is(t,"div")||tag_is(t,"li")||
             tag_is(t,"h1")||tag_is(t,"h2")||tag_is(t,"h3")||tag_is(t,"tr")){
       FLUSH();
     }
     p=end+1; continue;
   }
   if(inTitle){
     size_t n=strlen(pageTitle);
     if(n<250&&*p!='\n'&&*p!='\r'){pageTitle[n]=*p;pageTitle[n+1]=0;}
     p++; continue;
   }
   if(tn<sizeof(text)-2){
     char c=*p;
     if(c=='\n'||c=='\r'||c=='\t')c=' ';
     if(!(c==' '&&tn&&text[tn-1]==' '))text[tn++]=c;
   }
   p++;
 }
 FLUSH();
 if(!pageTitle[0])snprintf(pageTitle,sizeof(pageTitle),"%s",base);
 if(lineCount==0)add_line("(本文を取得できませんでした。JavaScript必須のページかもしれません)");
 #undef FLUSH
}

typedef struct{char *data;size_t size,cap;}MemBuf;
static size_t mem_write(void *ptr,size_t sz,size_t nm,void *ud){
 MemBuf *m=ud; size_t add=sz*nm;
 if(m->size+add>MAX_PAGE)return 0;
 if(m->size+add+1>m->cap){size_t nc=(m->size+add+1)*2;char *nd=realloc(m->data,nc);
   if(!nd)return 0;m->data=nd;m->cap=nc;}
 memcpy(m->data+m->size,ptr,add);m->size+=add;m->data[m->size]=0;return add;
}
static const char *HOME_HTML=
 "<html><head><title>ホーム</title></head><body>"
 "<h1>Webブラウザ</h1><p>広告ブロック内蔵。XでURL、Yで検索。</p>"
 "<p><a href=\"https://ja.wikipedia.org/\">Wikipedia</a></p>"
 "<p><a href=\"https://www.google.co.jp/\">Google</a></p>"
 "<p><a href=\"https://www.yahoo.co.jp/\">Yahoo! JAPAN</a></p>"
 "<p><a href=\"https://news.yahoo.co.jp/\">Yahoo!ニュース</a></p>"
 "<p><a href=\"https://github.com/d51youkun/LumaPlus\">Luma+ (GitHub)</a></p>"
 "</body></html>";

static void navigate(const char *urlIn,bool pushHist){
 char url[1024]; snprintf(url,sizeof(url),"%s",urlIn);
 if(!strcmp(url,"about:home")){
   if(pushHist&&histCount<32)snprintf(history[histCount++],1024,"%s",curUrl);
   snprintf(curUrl,sizeof(curUrl),"%s",url);
   parse_html(HOME_HTML,url); say("ホーム"); return;
 }
 if(!strstr(url,"://")){
   char tmp[1024]; snprintf(tmp,sizeof(tmp),"https://%s",url);
   snprintf(url,sizeof(url),"%s",tmp);
 }
 if(host_blocked(url)){blockedCount++;say("広告/トラッカードメインを遮断しました");return;}
 say("読み込み中...");
 if(!ensure_net()){say("ネットワーク初期化に失敗しました");return;}
 MemBuf m={0};
 CURL *curl=curl_easy_init(); if(!curl){say("初期化失敗");return;}
 curl_easy_setopt(curl,CURLOPT_URL,url);
 curl_easy_setopt(curl,CURLOPT_USERAGENT,
   "Mozilla/5.0 (Nintendo 3DS) AppleWebKit/605.1.15 LumaBrowser/" VERSION);
 curl_easy_setopt(curl,CURLOPT_FOLLOWLOCATION,1L);
 curl_easy_setopt(curl,CURLOPT_MAXREDIRS,10L);
 curl_easy_setopt(curl,CURLOPT_CONNECTTIMEOUT,15L);
 curl_easy_setopt(curl,CURLOPT_TIMEOUT,60L);
 curl_easy_setopt(curl,CURLOPT_ACCEPT_ENCODING,"");
 curl_easy_setopt(curl,CURLOPT_WRITEFUNCTION,mem_write);
 curl_easy_setopt(curl,CURLOPT_WRITEDATA,&m);
 FILE *ca=fopen("sdmc:/config/ssl/cacert.pem","rb");
 if(ca){fclose(ca);curl_easy_setopt(curl,CURLOPT_CAINFO,"sdmc:/config/ssl/cacert.pem");}
 else{curl_easy_setopt(curl,CURLOPT_SSL_VERIFYPEER,0L);
      curl_easy_setopt(curl,CURLOPT_SSL_VERIFYHOST,0L);}
 CURLcode rc=curl_easy_perform(curl);
 long code=0; curl_easy_getinfo(curl,CURLINFO_RESPONSE_CODE,&code);
 char *eff=NULL; curl_easy_getinfo(curl,CURLINFO_EFFECTIVE_URL,&eff);
 char effUrl[1024]; snprintf(effUrl,sizeof(effUrl),"%s",eff?eff:url);
 curl_easy_cleanup(curl);
 if(rc!=CURLE_OK||!m.data){say("通信エラー %d / HTTP %ld",(int)rc,code);free(m.data);return;}
 if(pushHist&&histCount<32)snprintf(history[histCount++],1024,"%s",curUrl);
 snprintf(curUrl,sizeof(curUrl),"%s",effUrl);
 parse_html(m.data,effUrl);
 free(m.data);
 say("HTTP %ld  遮断:%d件",code,blockedCount);
}

static bool input_text(const char *hint,const char *initial,char *out,size_t outsz){
 SwkbdState sw; swkbdInit(&sw,SWKBD_TYPE_NORMAL,2,512);
 swkbdSetHintText(&sw,hint);
 swkbdSetButton(&sw,SWKBD_BUTTON_LEFT,"キャンセル",false);
 swkbdSetButton(&sw,SWKBD_BUTTON_RIGHT,"開く",true);
 if(initial&&initial[0])swkbdSetInitialText(&sw,initial);
 char buf[1024]="";
 SwkbdButton b=swkbdInputText(&sw,buf,sizeof(buf));
 if(b!=SWKBD_BUTTON_RIGHT||!buf[0])return false;
 snprintf(out,outsz,"%s",buf); return true;
}
static void url_encode(const char *in,char *out,size_t outsz){
 size_t o=0;
 for(size_t i=0;in[i]&&o+4<outsz;i++){
   unsigned char c=in[i];
   if(isalnum(c)||c=='-'||c=='_'||c=='.'||c=='~')out[o++]=c;
   else o+=snprintf(out+o,outsz-o,"%%%02X",c);
 }
 out[o]=0;
}
static void save_settings(void){
 mkdir("sdmc:/LumaBrowser",0777);
 FILE *f=fopen("sdmc:/LumaBrowser/settings.txt","w");
 if(f){fprintf(f,"adblock=%d\ndark=%d\nscript=%d\n",adBlock,darkMode,stripScript);fclose(f);}
}
static void load_settings(void){
 FILE *f=fopen("sdmc:/LumaBrowser/settings.txt","r"); if(!f)return;
 char line[128];
 while(fgets(line,sizeof(line),f)){
   int v; if(sscanf(line,"adblock=%d",&v)==1)adBlock=v;
   else if(sscanf(line,"dark=%d",&v)==1)darkMode=v;
   else if(sscanf(line,"script=%d",&v)==1)stripScript=v;
 }
 fclose(f);
}
static void extensions_menu(void){
 int sel=0;
 while(aptMainLoop()){
   hidScanInput(); u32 down=hidKeysDown();
   if(down&KEY_DUP)sel=(sel+2)%3;
   if(down&KEY_DDOWN)sel=(sel+1)%3;
   if(down&KEY_A){
     if(sel==0)adBlock=!adBlock; else if(sel==1)darkMode=!darkMode; else stripScript=!stripScript;
     save_settings();
   }
   if(down&(KEY_B|KEY_SELECT))break;
   C2D_TextBufClear(textBuf); C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
   C2D_TargetClear(top,colBg());C2D_SceneBegin(top);
   draw_text(10,10,0.65f,colText(),"拡張機能 (ネイティブ内蔵)");
   char buf[256];
   snprintf(buf,sizeof(buf),"%s 広告ブロック (AdGuard互換フィルタ): %s",sel==0?">":" ",adBlock?"ON":"OFF");
   draw_text(10,60,0.52f,colText(),buf);
   snprintf(buf,sizeof(buf),"%s ダークモード: %s",sel==1?">":" ",darkMode?"ON":"OFF");
   draw_text(10,92,0.52f,colText(),buf);
   snprintf(buf,sizeof(buf),"%s スクリプト/iframe除去: %s",sel==2?">":" ",stripScript?"ON":"OFF");
   draw_text(10,124,0.52f,colText(),buf);
   draw_text(10,170,0.48f,colGray(),"Chrome拡張そのものは3DSでは動作しません");
   draw_text(10,192,0.48f,colGray(),"A:切替  B:戻る");
   C2D_TargetClear(bottom,colBg());C2D_SceneBegin(bottom);
   C3D_FrameEnd(0);
 }
}

int main(void){
 gfxInitDefault(); C3D_Init(C3D_DEFAULT_CMDBUF_SIZE); C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
 C2D_Prepare();
 top=C2D_CreateScreenTarget(GFX_TOP,GFX_LEFT);
 bottom=C2D_CreateScreenTarget(GFX_BOTTOM,GFX_LEFT);
 font=C2D_FontLoadSystem(CFG_REGION_JPN);
 textBuf=C2D_TextBufNew(32768);
 lines=calloc(MAX_LINES,sizeof(char[LINE_LEN]));
 load_settings();
 navigate("about:home",false);
 while(aptMainLoop()){
   hidScanInput(); u32 down=hidKeysDown(); u32 held=hidKeysHeld();
   if(down&KEY_START)break;
   if(down&KEY_DDOWN&&scroll<lineCount-1)scroll++;
   if(down&KEY_DUP&&scroll>0)scroll--;
   if(held&KEY_CPAD_DOWN&&scroll<lineCount-1)scroll++;
   if(held&KEY_CPAD_UP&&scroll>0)scroll--;
   if(down&KEY_R&&linkCount)linkSel=(linkSel+1)%linkCount;
   if(down&KEY_L&&linkCount)linkSel=(linkSel+linkCount-1)%linkCount;
   if(down&KEY_A&&linkCount)navigate(links[linkSel],true);
   if(down&KEY_B&&histCount>0){char u[1024];snprintf(u,sizeof(u),"%s",history[--histCount]);navigate(u,false);}
   if(down&KEY_X){char u[1024];if(input_text("URLを入力","https://",u,sizeof(u)))navigate(u,true);}
   if(down&KEY_Y){char q[512];if(input_text("検索キーワード","",q,sizeof(q))){
     char enc[1024],u[1400];url_encode(q,enc,sizeof(enc));
     snprintf(u,sizeof(u),"https://html.duckduckgo.com/html/?q=%s",enc);navigate(u,true);}}
   if(down&KEY_SELECT)extensions_menu();
   draw();
 }
 save_settings();
 if(netReady){curl_global_cleanup(); socExit();}
 C2D_TextBufDelete(textBuf); C2D_FontFree(font);
 C2D_Fini(); C3D_Fini(); gfxExit();
 return 0;
}
