#include "../board/main/provision_portal.h"
#include <assert.h>
#include <stdio.h>
using namespace provision::portal;

static bool route(const char* method,const char* fields,Route expected,size_t bytes=0){
    char text[1536]={};
    int n=snprintf(text,sizeof text,"%s HTTP/1.1\r\n%s",method,fields);
    assert(n>0&&n<int(sizeof text));
    size_t length=987;
    return parse(text,length)==expected && (expected==Reject||length==bytes);
}
#define HOST "Host: 192.168.4.1\r\n"
#define ORIGIN "Origin: http://192.168.4.1\r\n"
#define FLAG "X-Gongga: 1\r\n"
#define TYPE "Content-Type: application/octet-stream\r\n"
#define BYTES "Content-Length: 28\r\n"
#define FIELDS HOST ORIGIN FLAG TYPE BYTES
int main(){
    assert(route("GET /",HOST,Home));
    assert(route("GET /","host: 192.168.4.1:80\r\nSec-Fetch-Site: none\r\n",Home));
    assert(route("GET /state",HOST FLAG,Check));
    assert(route("POST /join",FIELDS,Join,28));
    assert(route("POST /join",FIELDS "Sec-Fetch-Site: same-origin\r\n",Join,28));
    assert(route("POST /join",HOST ORIGIN FLAG TYPE "Content-Length: 97\r\n",Join,97));
    assert(route("GET /state",HOST,Reject));
    assert(route("OPTIONS /join",FIELDS,Reject));
    assert(route("GET /join",FIELDS,Reject));
    assert(route("GET /?test=1",HOST,Reject));
    assert(route("GET /","Host: unrelated.invalid\r\n",Reject));
    assert(route("POST /join",HOST FLAG TYPE BYTES,Reject));
    assert(route("POST /join",HOST ORIGIN TYPE BYTES,Reject));
    assert(route("POST /join",HOST FLAG TYPE BYTES "Origin: null\r\n",Reject));
    assert(route("POST /join",HOST FLAG TYPE BYTES "Origin: https://other.invalid\r\n",Reject));
    assert(route("POST /join",FIELDS "Sec-Fetch-Site: cross-site\r\n",Reject));
    assert(route("POST /join",FIELDS HOST,Reject));
    assert(route("POST /join",FIELDS ORIGIN,Reject));
    assert(route("POST /join",FIELDS BYTES,Reject));
    assert(route("POST /join",FIELDS "Transfer-Encoding: chunked\r\n",Reject));
    assert(route("POST /join",HOST ORIGIN FLAG TYPE "Content-Length: 98\r\n",Reject));
    assert(route("POST /join",HOST ORIGIN FLAG TYPE "Content-Length: -1\r\n",Reject));
    assert(route("POST /join",HOST ORIGIN FLAG TYPE "Content-Length: 99999999999999999\r\n",Reject));
    assert(route("POST /join",HOST ORIGIN FLAG BYTES "Content-Type: text/plain\r\n",Reject));
    Profile out{};
    uint8_t data[100];memset(data,'a',sizeof data);
    data[0]=32;
    assert(decode(data,97,out)&&strlen(out.name)==32&&strlen(out.password)==64);
    data[96]='Z';
    assert(!decode(data,97,out));
    assert(decode(data,96,out));
    assert(!decode(data,98,out));
    assert(!decode(data,40,out));
    assert(decode(data,41,out));
    assert(decode(data,33,out)&&!out.password[0]);
    assert(!decode(data,32,out));
    assert(!decode(data,0,out));
    data[0]=33;assert(!decode(data,44,out));
    data[0]=0;assert(!decode(data,44,out));
    data[0]=6;memcpy(data+1,"中文",6);
    assert(decode(data,7,out)&&!strcmp(out.name,"中文"));
    data[2]=0;
    assert(!decode(data,7,out));
    data[2]=13;
    assert(!decode(data,7,out));
    wipe(&out,sizeof out);
    for(size_t i=0;i<sizeof out;i++)assert(reinterpret_cast<unsigned char*>(&out)[i]==0);
    puts("OK: 24 HTTP origin/route/bounds tests, 15 credential and wipe checks");
}
