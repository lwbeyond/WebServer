#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>

namespace {

std::string UrlEncode(const std::string& input) {
    static const char hex[] = "0123456789ABCDEF";
    std::string out;
    for(unsigned char c : input) {
        if((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            out.push_back(static_cast<char>(c));
        } else if(c == ' ') {
            out.push_back('+');
        } else {
            out.push_back('%');
            out.push_back(hex[(c >> 4) & 0xF]);
            out.push_back(hex[c & 0xF]);
        }
    }
    return out;
}

std::string ReadFile(const std::string& path) {
    std::ifstream in(path.c_str(), std::ios::in);
    if(!in.is_open()) {
        return "";
    }
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::string DefaultCode() {
    return
        "#include <iostream>\n"
        "using namespace std;\n"
        "int main(){\n"
        "    long long a=0,b=0;\n"
        "    if(!(cin>>a>>b)) return 0;\n"
        "    cout << (a + b) << \"\\n\";\n"
        "    return 0;\n"
        "}\n";
}

int ConnectTo(const std::string& host, int port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if(fd < 0) {
        return -1;
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));
    if(inet_pton(AF_INET, host.c_str(), &addr.sin_addr) <= 0) {
        close(fd);
        return -1;
    }
    if(connect(fd, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

std::string SendRequest(const std::string& host, int port, const std::string& request) {
    int fd = ConnectTo(host, port);
    if(fd < 0) {
        return "connect failed";
    }
    size_t total = 0;
    while(total < request.size()) {
        ssize_t sent = send(fd, request.data() + total, request.size() - total, 0);
        if(sent <= 0) {
            close(fd);
            return "send failed";
        }
        total += static_cast<size_t>(sent);
    }
    std::string response;
    char buff[4096];
    while(true) {
        ssize_t len = recv(fd, buff, sizeof(buff), 0);
        if(len <= 0) {
            break;
        }
        response.append(buff, buff + len);
    }
    close(fd);
    return response;
}

} // namespace

int main(int argc, char** argv) {
    std::string host = "127.0.0.1";
    int port = 1316;
    std::string username = "demo";
    std::string password = "demo";
    int problemId = 1;
    std::string codeFile;

    for(int i = 1; i < argc; i++) {
        std::string arg = argv[i];
        if(arg == "--host" && i + 1 < argc) {
            host = argv[++i];
        } else if(arg == "--port" && i + 1 < argc) {
            port = std::atoi(argv[++i]);
        } else if(arg == "--user" && i + 1 < argc) {
            username = argv[++i];
        } else if(arg == "--password" && i + 1 < argc) {
            password = argv[++i];
        } else if(arg == "--problem" && i + 1 < argc) {
            problemId = std::atoi(argv[++i]);
        } else if(arg == "--code-file" && i + 1 < argc) {
            codeFile = argv[++i];
        }
    }

    std::string code = codeFile.empty() ? DefaultCode() : ReadFile(codeFile);
    if(code.empty()) {
        std::cerr << "code empty\n";
        return 1;
    }

    std::string getReq = "GET /api/problems HTTP/1.1\r\nHost: " + host +
                         "\r\nConnection: close\r\n\r\n";
    std::cout << "[GET /api/problems]\n" << SendRequest(host, port, getReq) << "\n";

    std::ostringstream loginBody;
    loginBody << "username=" << UrlEncode(username);
    loginBody << "&password=" << UrlEncode(password);

    std::string loginPayload = loginBody.str();
    std::ostringstream loginReq;
    loginReq << "POST /api/login HTTP/1.1\r\n";
    loginReq << "Host: " << host << "\r\n";
    loginReq << "Content-Type: application/x-www-form-urlencoded\r\n";
    loginReq << "Content-Length: " << loginPayload.size() << "\r\n";
    loginReq << "Connection: close\r\n\r\n";
    loginReq << loginPayload;

    std::cout << "[POST /api/login]\n" << SendRequest(host, port, loginReq.str()) << "\n";

    std::ostringstream body;
    body << "username=" << UrlEncode(username);
    body << "&problem_id=" << problemId;
    body << "&code=" << UrlEncode(code);

    std::string payload = body.str();
    std::ostringstream req;
    req << "POST /api/submit HTTP/1.1\r\n";
    req << "Host: " << host << "\r\n";
    req << "Content-Type: application/x-www-form-urlencoded\r\n";
    req << "Content-Length: " << payload.size() << "\r\n";
    req << "Connection: close\r\n\r\n";
    req << payload;

    std::cout << "[POST /api/submit]\n" << SendRequest(host, port, req.str()) << "\n";
    return 0;
}
