#include "httprequest.h"

#include <algorithm>
#include <cassert>
#include <cctype>
#include <cstdlib>
using namespace std;

namespace {

std::string ToLower(std::string value) {
    for(char& ch : value) {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return value;
}

} // namespace

const unordered_set<string> HttpRequest::DEFAULT_HTML{
            "/index", "/register", "/login",
             "/welcome", "/oj", };

void HttpRequest::Init() {
    method_ = path_ = version_ = body_ = "";
    state_ = REQUEST_LINE;
    header_.clear();
    post_.clear();
    query_.clear();
}

bool HttpRequest::IsKeepAlive() const {
    auto it = header_.find("connection");
    if(it != header_.end()) {
        return ToLower(it->second) == "keep-alive" && version_ == "1.1";
    }
    return false;
}

bool HttpRequest::parse(Buffer& buff) {
    const char CRLF[] = "\r\n";
    if(buff.readableBytes() <= 0) {
        return false;
    }
    while(buff.readableBytes() && state_ != FINISH) {
        const char* lineEnd = search(buff.peek(), buff.beginWriteConst(), CRLF, CRLF + 2);
        std::string line(buff.peek(), lineEnd);
        switch(state_)
        {
        case REQUEST_LINE:
            if(!ParseRequestLine_(line)) {
                return false;
            }
            ParsePath_();
            break;    
        case HEADERS:
            ParseHeader_(line);
            if(buff.readableBytes() <= 2) {
                state_ = FINISH;
            }
            break;
        case BODY: {
            size_t bodyLen = buff.readableBytes();
            auto it = header_.find("content-length");
            if(it != header_.end()) {
                bodyLen = std::min(bodyLen, static_cast<size_t>(
                    std::strtoull(it->second.c_str(), nullptr, 10)));
            }
            ParseBody_(std::string(buff.peek(), bodyLen));
            buff.retrieve(bodyLen);
            continue;
        }
        default:
            break;
        }
        if(lineEnd == buff.beginWrite()) { break; }
        buff.retrieveUntil(lineEnd + 2);
    }
    LOG_DEBUG("[%s], [%s], [%s]", method_.c_str(), path_.c_str(), version_.c_str());
    return true;
}

void HttpRequest::ParsePath_() {
    string queryStr;
    size_t qPos = path_.find('?');
    if(qPos != string::npos) {
        queryStr = path_.substr(qPos + 1);
        path_ = path_.substr(0, qPos);
        ParseQuery_(queryStr);
    }

    if(path_ == "/") {
        path_ = "/index.html"; 
    }
    else {
        for(auto &item: DEFAULT_HTML) {
            if(item == path_) {
                path_ += ".html";
                break;
            }
        }
    }
}

bool HttpRequest::ParseRequestLine_(const string& line) {
    regex patten("^([^ ]*) ([^ ]*) HTTP/([^ ]*)$");
    smatch subMatch;
    if(regex_match(line, subMatch, patten)) {   
        method_ = subMatch[1];
        path_ = subMatch[2];
        version_ = subMatch[3];
        state_ = HEADERS;
        return true;
    }
    LOG_ERROR("RequestLine Error");
    return false;
}

void HttpRequest::ParseHeader_(const string& line) {
    regex patten("^([^:]*): ?(.*)$");
    smatch subMatch;
    if(regex_match(line, subMatch, patten)) {
        header_[ToLower(subMatch[1])] = subMatch[2];
    }
    else {
        state_ = BODY;
    }
}

void HttpRequest::ParseBody_(const string& line) {
    body_ = line;
    ParsePost_();
    state_ = FINISH;
    LOG_DEBUG("Body:%s, len:%d", line.c_str(), line.size());
}

int HttpRequest::ConverHex(char ch) {
    if(ch >= 'A' && ch <= 'F') return ch -'A' + 10;
    if(ch >= 'a' && ch <= 'f') return ch -'a' + 10;
    if(ch >= '0' && ch <= '9') return ch - '0';
    return 0;
}

void HttpRequest::ParsePost_() {
    auto it = header_.find("content-type");
    if(method_ == "POST" && it != header_.end() &&
       it->second == "application/x-www-form-urlencoded") {
        ParseFromUrlencoded_();
    }   
}

void HttpRequest::ParseFromUrlencoded_() {
    if(body_.empty()) {
        return;
    }
    ParseKeyValue_(body_, post_);
}

void HttpRequest::ParseQuery_(const std::string& queryStr) {
    if(queryStr.empty()) {
        return;
    }
    ParseKeyValue_(queryStr, query_);
}

void HttpRequest::ParseKeyValue_(const std::string& content,
                                 std::unordered_map<std::string, std::string>& out) {
    string key, value;
    int num = 0;
    int n = static_cast<int>(content.size());
    int i = 0, j = 0;
    string temp = content;

    for(; i < n; i++) {
        char ch = temp[i];
        switch (ch) {
        case '=':
            key = temp.substr(j, i - j);
            j = i + 1;
            break;
        case '+':
            temp[i] = ' ';
            break;
        case '%':
            if(i + 2 < n) {
                num = ConverHex(temp[i + 1]) * 16 + ConverHex(temp[i + 2]);
                temp[i + 2] = static_cast<char>(num);
                temp.erase(i, 2);
                n -= 2;
            }
            break;
        case '&':
            value = temp.substr(j, i - j);
            j = i + 1;
            out[key] = value;
            LOG_DEBUG("%s = %s", key.c_str(), value.c_str());
            break;
        default:
            break;
        }
    }
    assert(j <= i);
    if(!key.empty() && j <= i) {
        value = temp.substr(j, i - j);
        out[key] = value;
    }
}

std::string HttpRequest::path() const{
    return path_;
}

std::string& HttpRequest::path(){
    return path_;
}
std::string HttpRequest::method() const {
    return method_;
}

std::string HttpRequest::version() const {
    return version_;
}

std::string HttpRequest::GetPost(const std::string& key) const {
    assert(key != "");
    if(post_.count(key) == 1) {
        return post_.find(key)->second;
    }
    return "";
}

std::string HttpRequest::GetPost(const char* key) const {
    assert(key != nullptr);
    if(post_.count(key) == 1) {
        return post_.find(key)->second;
    }
    return "";
}

std::string HttpRequest::GetQuery(const std::string& key) const {
    if(query_.count(key) == 1) {
        return query_.find(key)->second;
    }
    return "";
}
