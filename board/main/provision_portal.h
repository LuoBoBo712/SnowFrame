#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>

namespace provision::portal {
struct Profile {
    char name[33], password[65];
};
inline void wipe(void* data,size_t n){
    auto* p=static_cast<volatile uint8_t*>(data);
    while(n--)*p++=0;
}
inline bool valid(const Profile& p){
    size_t a=strnlen(p.name,sizeof p.name), b=strnlen(p.password,sizeof p.password);
    if(!a || a>32 || b>64 || (b&&b<8))return false;
    for(size_t i=0;i<a;i++)if(uint8_t(p.name[i])<32 || p.name[i]==127)return false;
    for(size_t i=0;i<b;i++){
        unsigned char c=p.password[i];
        if(c<32 || c==127)return false;
        if(b==64 && !(('0'<=c&&c<='9')||('A'<=c&&c<='F')||('a'<=c&&c<='f')))return false;
    }
    return true;
}
// One byte of SSID length, UTF-8 SSID, password bytes. No credentials in URLs.
inline bool decode(const uint8_t* p,size_t n,Profile& result){
    if(n<2||n>97||!p[0]||p[0]>32||n<1u+p[0]||n-1u-p[0]>64||memchr(p+1,0,n-1))return false;
    Profile tmp{};
    memcpy(tmp.name,p+1,p[0]);
    memcpy(tmp.password,p+1+p[0],n-1-p[0]);
    const bool ok=valid(tmp);
    if(ok)result=tmp;
    wipe(&tmp,sizeof tmp);
    return ok;
}
enum Route { Reject, Home, Check, Join };
// Input is a mutable NUL-terminated header ending at the final CRLF.
inline Route parse(char* h,size_t& length){
    length=0;
    auto* line=strstr(h,"\r\n");
    if(!line)return Reject;
    *line=0;
    Route path=Reject;
    if(!strcmp(h,"GET / HTTP/1.1"))path=Home;
    if(!strcmp(h,"GET /state HTTP/1.1"))path=Check;
    if(!strcmp(h,"POST /join HTTP/1.1"))path=Join;
    if(path==Reject)return Reject;
    bool host=false,origin=false,flag=false,body=false,size=false;
    for(char* a=line+2;*a;){
        auto* end=strstr(a,"\r\n");
        if(!end)return Reject;
        *end=0;
        auto* colon=strchr(a,':');
        if(!colon||colon==a)return Reject;
        for(auto* k=a;k<colon;k++)
            if(!((*k>='a'&&*k<='z')||(*k>='A'&&*k<='Z')||
                 (*k>='0'&&*k<='9')||*k=='-'||*k=='_'))return Reject;
        *colon=0;
        auto* value=colon+1;
        while(*value==' '||*value=='\t')value++;
        for(char* k=value;*k;k++)if(uint8_t(*k)<32 || *k==127)return Reject;
        if(!strcasecmp(a,"Host")){
            if(host || (strcmp(value,"192.168.4.1") && strcmp(value,"192.168.4.1:80")))return Reject;
            host=true;
        }else if(!strcasecmp(a,"Origin")){
            if(origin || strcmp(value,"http://192.168.4.1"))return Reject;
            origin=true;
        }else if(!strcasecmp(a,"Sec-Fetch-Site")){
            if(strcmp(value,"same-origin") && strcmp(value,"none"))return Reject;
        }else if(!strcasecmp(a,"X-Gongga")){
            if(flag || strcmp(value,"1"))return Reject;
            flag=true;
        }else if(!strcasecmp(a,"Content-Type")){
            if(body || strcasecmp(value,"application/octet-stream"))return Reject;
            body=true;
        }else if(!strcasecmp(a,"Content-Length")){
            if(size || !*value)return Reject;
            size=true;
            for(char* k=value;*k;k++){
                if(*k<'0'||*k>'9')return Reject;
                length=length*10+(*k-'0');
                if(length>97)return Reject;
            }
        }else if(!strcasecmp(a,"Transfer-Encoding")||!strcasecmp(a,"Expect"))return Reject;
        a=end+2;
    }
    if(!host || (path!=Home&&!flag))return Reject;
    if(path==Join)return origin&&body&&size&&length>=2 ? Join : Reject;
    return !length?path:Reject;
}
inline constexpr char page[]=R"PORTAL(<!doctype html>
<html lang="zh-CN"><meta charset="utf-8"><meta name="viewport" content="width=device-width,initial-scale=1">
<title>贡嘎 · 设置无线网络</title>
<style>
*{box-sizing:border-box}body{margin:0;color:#eff6ff;background:linear-gradient(#192d47,#081320);min-height:100svh;font:16px/1.6 system-ui,sans-serif}
main{max-width:27rem;margin:auto;padding:9vh 25px 30px}h1{font-weight:550;font-size:26px;margin:.25em 0}
small{letter-spacing:.15em;color:#ffd79c}p{color:#c2d3e7;font-size:14px}
input,button{font:inherit;width:100%;border:1px solid #476279;background:#101e30;color:white;padding:12px;border-radius:12px;margin:.4em 0 1.2em}
input:focus{outline:2px solid #b5deff}button{border:0;color:#162538;background:#ffd8a1;font-weight:bold;margin-bottom:4px}button:disabled{opacity:.55}
#tip{color:#ffdda8;min-height:3em}</style>
<main><small>贡嘎 · 雪山画框</small><h1>连接无线网络</h1>
<p>请填写家里的 2.4 GHz 网络。手机提示暂无互联网时，请保持连接画框热点。</p>
<form id="setup" autocomplete="off">
<label>网络名称<input id="ssid" required maxlength="32" autocomplete="off" autocapitalize="none" spellcheck="false" placeholder="Wi-Fi 名称"></label>
<label>网络密码<input type="password" id="pw" maxlength="64" autocomplete="new-password" placeholder="开放网络可留空"></label>
<button disabled>连接并保存</button></form>
<p id="tip" role="status" aria-live="polite">正在连接画框…</p>
<p>仅在联网成功后保存。热点最多开启 5 分钟，连接成功后将自动关闭。连接时可能短暂断开，请以画框上的状态为准。</p>
<noscript>请在浏览器中开启 JavaScript。</noscript></main>
<script>
const ui=document.querySelector('form'),btn=ui.querySelector('button'),tip=document.querySelector('#tip'),nameBox=document.querySelector('#ssid'),pw=ui.querySelector('#pw');
const options={mode:'same-origin',cache:'no-store',credentials:'omit',redirect:'error'};
let busy=false,finished=false;
function state(s){
  if(finished)return;
  finished=s==='ok';
  btn.disabled=finished||s==='checking';
  tip.textContent=({idle:'仅用于这台画框，连接之前不会覆盖原有配置。',checking:'正在连接，请稍候…',ok:'已保存。请切回原来的无线网络。',failed:'连接未成功，请检查名称、密码和频段后重试。',storage:'保存未成功，请重试。',invalid:'请检查网络名称和密码的长度。'})[s]||'暂时联系不到画框，请查看屏幕上的网络状态。';
}
async function poll(){
  if(finished||busy)return;
  try{
    const r=await fetch('/state',{...options,headers:{'X-Gongga':'1'}});
    const s=await r.text();
    if(!busy&&s!=='idle')state(s);
    else if(!busy&&btn.disabled&&s==='idle')state(s);
  }catch{if(!busy)state('lost')}
}
ui.onsubmit=async e=>{
  e.preventDefault();
  if(busy||finished)return;
  const enc=new TextEncoder(),n=enc.encode(nameBox.value),p=enc.encode(pw.value);
  if(!n.length||n.length>32||p.length>64||(p.length>0&&p.length<8)||(p.length===64&&!/^[a-fA-F0-9]{64}$/.test(pw.value))){p.fill(0);state('invalid');return}
  const data=new Uint8Array(1+n.length+p.length);
  data[0]=n.length; data.set(n,1);data.set(p,1+n.length);p.fill(0);pw.value='';
  busy=true;state('checking');
  try{
    const r=await fetch('/join',{...options,method:'POST',headers:{'Content-Type':'application/octet-stream','X-Gongga':'1'},body:data});
    state(await r.text());
  }catch{state('lost')}
  finally{busy=false;data.fill(0)}
};
poll();setInterval(poll,1100);
</script></html>)PORTAL";
}
