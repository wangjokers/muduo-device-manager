#include "ManagementHttp.h"
#include "WebAssets.h"
#include "Buffer.h"
#include "EventLoop.h"
#include "TcpConnection.h"
#include <algorithm>
#include <cctype>
#include <sstream>

namespace {
bool decimal(const std::string &s, size_t *value) {
    if (s.empty() || s.size()>5) return false;
    *value=0;
    for (char c:s) { if (c<'0'||c>'9') return false; *value=*value*10+c-'0'; }
    return true;
}
std::string trim(const std::string &s) {
    size_t a=s.find_first_not_of(" \t"), b=s.find_last_not_of(" \t");
    return a==std::string::npos?"":s.substr(a,b-a+1);
}
}
ManagementHttp::ManagementHttp(EventLoop *loop, uint16_t port, ManagementState &state)
    : loop_(loop), state_(state),
      authority_("127.0.0.1"+(port==80?std::string():":"+std::to_string(port))),
      localhostAuthority_("localhost"+(port==80?std::string():":"+std::to_string(port))),
      server_(loop, InetAddress(port,"127.0.0.1"),"ManagementHttp") {
    server_.setThreadNum(0);
    server_.setConnectionCallback([this](const TcpConnectionPtr &c){onConnection(c);});
    server_.setMessageCallback([this](const TcpConnectionPtr &c,Buffer *b,Timestamp t){onMessage(c,b,t);});
}
void ManagementHttp::start() { server_.start(); }
void ManagementHttp::onConnection(const TcpConnectionPtr &c) {
    if (c->connected()) {
        if (requests_.size()>=64) { c->forceClose(); return; }
        std::weak_ptr<TcpConnection> weak=c;
        Request r;
        r.timer=loop_->runAfter(5.0,[weak](){auto c=weak.lock(); if(c) c->forceClose();});
        requests_[c->name()]=r;
    } else {
        auto it=requests_.find(c->name());
        if (it!=requests_.end()) { loop_->cancel(it->second.timer); requests_.erase(it); }
    }
}
void ManagementHttp::respond(const TcpConnectionPtr &c,const std::string &status,
                             const std::string &body,const std::string &type) {
    auto it=requests_.find(c->name());
    if (it==requests_.end() || it->second.done) return;
    it->second.done=true;
    c->send("HTTP/1.1 "+status+"\r\nContent-Type: "+type+"\r\nContent-Length: "+std::to_string(body.size())+
        "\r\nConnection: close\r\nCache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\n"
        "Content-Security-Policy: default-src 'self'; script-src 'self'; style-src 'self'; connect-src 'self'; frame-ancestors 'none'; base-uri 'none'; form-action 'none'\r\n\r\n"+body);
    c->shutdown();
}
void ManagementHttp::onMessage(const TcpConnectionPtr &c,Buffer *b,Timestamp) {
    auto current=requests_.find(c->name());
    if (current==requests_.end() || current->second.done) { b->retrieveAll(); return; }
    auto fail=[&](const std::string &status,const std::string &error) {
        b->retrieveAll(); respond(c,status,"{\"error\":"+jsonString(error)+"}");
    };
    if (b->readableBytes()>12288) {fail("413 Payload Too Large","Request exceeds 12 KiB"); return;}
    std::string input(b->peek(),b->readableBytes());
    size_t end=input.find("\r\n\r\n");
    if (end==std::string::npos) {
        if(input.size()>8192) fail("431 Request Header Fields Too Large","Headers exceed 8 KiB");
        return;
    }
    if(end>8192) {fail("431 Request Header Fields Too Large","Headers exceed 8 KiB"); return;}
    std::istringstream line(input.substr(0,input.find("\r\n")));
    std::string method,path,version,extra;
    line>>method>>path>>version>>extra;
    if((version!="HTTP/1.1" && version!="HTTP/1.0")||!extra.empty()||path.empty()) {
        fail("400 Bad Request","Invalid request line"); return;
    }
    std::map<std::string,std::string> headers;
    size_t pos=input.find("\r\n")+2;
    while(pos<end) {
        size_t next=input.find("\r\n",pos), colon=input.find(':',pos);
        if(colon==std::string::npos||colon>=next||colon==pos) {fail("400 Bad Request","Invalid header");return;}
        std::string key=input.substr(pos,colon-pos),value=trim(input.substr(colon+1,next-colon-1));
        for(char &ch:key) {
            if(!std::isalnum(static_cast<unsigned char>(ch)) && ch!='-') {fail("400 Bad Request","Invalid header name");return;}
            ch=std::tolower(static_cast<unsigned char>(ch));
        }
        for(unsigned char ch:value) if(ch<32 || ch==127) {fail("400 Bad Request","Invalid header value");return;}
        if(!headers.emplace(key,value).second) {fail("400 Bad Request","Duplicate header");return;}
        pos=next+2;
    }
    if(headers["host"]!=authority_ && headers["host"]!=localhostAuthority_) {
        fail("403 Forbidden","Use the localhost management address");return;
    }
    if(headers.count("transfer-encoding") || headers.count("expect")) {
        fail("400 Bad Request","Transfer-Encoding and Expect are unsupported");return;
    }
    size_t length=0;
    if(headers.count("content-length") && !decimal(headers["content-length"],&length)) {
        fail("400 Bad Request","Invalid Content-Length");return;
    }
    if(length>4096) {fail("413 Payload Too Large","Body exceeds 4 KiB");return;}
    if(input.size()<end+4+length) return;
    if(input.size()!=end+4+length) {fail("400 Bad Request","Pipelining or trailing bytes are unsupported");return;}
    std::string body=input.substr(end+4,length); b->retrieveAll();
    if(method=="GET") {
        if(length) {fail("400 Bad Request","GET body unsupported");return;}
        if(path=="/") respond(c,"200 OK",kWebIndex,"text/html; charset=utf-8");
        else if(path=="/app.css") respond(c,"200 OK",kWebCss,"text/css; charset=utf-8");
        else if(path=="/app.js") respond(c,"200 OK",kWebJs,"text/javascript; charset=utf-8");
        else if(path=="/api/devices") respond(c,"200 OK",state_.json());
        else fail("404 Not Found","Unknown endpoint");
    } else if(method=="POST" && path=="/api/expected-dns") {
        // Exact same-origin + custom header protects local writes from web pages/forms.
        if(headers["origin"]!="http://"+headers["host"] || headers["x-management-request"]!="1") {
            fail("403 Forbidden","Same-origin management request required");return;
        }
        if(headers["content-type"]!="text/plain; charset=utf-8") {
            fail("415 Unsupported Media Type","Expected text/plain; charset=utf-8");return;
        }
        if(!headers.count("content-length")) {fail("411 Length Required","Content-Length required");return;}
        // Body: device ID on first line, followed by zero to eight DNS address lines.
        size_t split=body.find('\n');
        if(split==std::string::npos || split==0 || split>1024 || body.find('\r')!=std::string::npos || body.find('\0')!=std::string::npos) {
            fail("400 Bad Request","Expected device ID then newline-separated DNS addresses");return;
        }
        std::string id=body.substr(0,split),error;
        std::vector<std::string> dns;
        std::string rest=body.substr(split+1);
        if(!rest.empty()) {
            size_t start=0;
            do {size_t e=rest.find('\n',start);dns.push_back(rest.substr(start,e==std::string::npos?e:e-start));
                if(e==std::string::npos) break;
                start=e+1;
            } while(true);
        }
        if(!state_.updateDns(id,dns,&error)) {fail("422 Unprocessable Entity",error);return;}
        respond(c,"200 OK",state_.json());
    } else fail("405 Method Not Allowed","Unsupported method or write endpoint");
}
