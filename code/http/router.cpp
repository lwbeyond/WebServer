/*
 * Simple HTTP router for API endpoints.
 */
#include "router.h"

#include <cstdlib>

#include "../log/log.h"
#include "../oj/ojservice.h"

namespace {

std::string EscapeJson(const std::string& input) {
    std::string out;
    out.reserve(input.size());
    for(char ch : input) {
        switch(ch) {
        case '\\':
            out += "\\\\";
            break;
        case '"':
            out += "\\\"";
            break;
        case '\n':
            out += "\\n";
            break;
        case '\r':
            out += "\\r";
            break;
        case '\t':
            out += "\\t";
            break;
        default:
            out += ch;
            break;
        }
    }
    return out;
}

} // namespace

void Router::Register(const std::string& path, Handler handler) {
    handlers_[path] = std::move(handler);
}

bool Router::Route(const HttpRequest& request, Buffer& out, bool keepAlive) const {
    const std::string& path = request.path();
    if(path.rfind("/api/", 0) != 0) {
        return false;
    }
    auto it = handlers_.find(path);
    if(it == handlers_.end()) {
        BuildResponse_(404, "application/json", "{\"error\":\"unknown_api\"}", keepAlive, out);
        return true;
    }
    std::string body;
    int code = 200;
    std::string contentType = "application/json";
    it->second(request, body, code, contentType);
    BuildResponse_(code, contentType, body, keepAlive, out);
    return true;
}

void Router::RegisterDefaultRoutes() {
    Register("/api/register", [](const HttpRequest& req, std::string& body, int& code, std::string&) {
        UserAuthResult result = OjService::RegisterUser(req.GetPost("username"), req.GetPost("password"));
        if(result.status == "INVALID") {
            code = 400;
        } else if(result.status == "USER_EXISTS") {
            code = 409;
        } else if(!result.ok) {
            code = 500;
        }
        body = "{\"status\":\"" + EscapeJson(result.status) +
            "\",\"detail\":\"" + EscapeJson(result.detail) +
            "\",\"username\":\"" + EscapeJson(result.username) + "\"}";
    });

    Register("/api/login", [](const HttpRequest& req, std::string& body, int& code, std::string&) {
        UserAuthResult result = OjService::LoginUser(req.GetPost("username"), req.GetPost("password"));
        if(result.status == "INVALID") {
            code = 400;
        } else if(result.status == "NO_USER" || result.status == "BAD_PASSWORD") {
            code = 401;
        } else if(!result.ok) {
            code = 500;
        }
        body = "{\"status\":\"" + EscapeJson(result.status) +
            "\",\"detail\":\"" + EscapeJson(result.detail) +
            "\",\"username\":\"" + EscapeJson(result.username) + "\"}";
    });

    Register("/api/problems", [](const HttpRequest&, std::string& body, int& code, std::string&) {
        std::vector<ProblemSummary> list;
        if(!OjService::ListProblems(list)) {
            code = 500;
            body = "{\"error\":\"db_error\"}";
            return;
        }
        body = "{\"items\":[";
        for(size_t i = 0; i < list.size(); i++) {
            body += "{\"id\":" + std::to_string(list[i].id) + ",\"title\":\"" +
                EscapeJson(list[i].title) + "\"}";
            if(i + 1 < list.size()) {
                body += ",";
            }
        }
        body += "]}";
    });

    Register("/api/problem", [](const HttpRequest& req, std::string& body, int& code, std::string&) {
        std::string idStr = req.GetQuery("id");
        int id = std::atoi(idStr.c_str());
        ProblemDetail detail;
        if(id <= 0 || !OjService::GetProblem(id, detail)) {
            code = 404;
            body = "{\"error\":\"not_found\"}";
            return;
        }
        body = "{\"id\":" + std::to_string(detail.id) + ",";
        body += "\"title\":\"" + EscapeJson(detail.title) + "\",";
        body += "\"description\":\"" + EscapeJson(detail.description) + "\",";
        body += "\"input_example\":\"" + EscapeJson(detail.inputExample) + "\",";
        body += "\"output_example\":\"" + EscapeJson(detail.outputExample) + "\"}";
    });

    Register("/api/submit", [](const HttpRequest& req, std::string& body, int& code, std::string&) {
        std::string username = req.GetPost("username");
        std::string problemIdStr = req.GetPost("problem_id");
        std::string codeText = req.GetPost("code");
        int problemId = std::atoi(problemIdStr.c_str());
        OjResult result = OjService::Evaluate(username, problemId, codeText);
        if(result.status == "ERROR") {
            code = 400;
        }
        body = "{\"status\":\"" + EscapeJson(result.status) +
            "\",\"detail\":\"" + EscapeJson(result.detail) + "\"}";
    });
}

void Router::BuildResponse_(int code, const std::string& contentType,
                            const std::string& body, bool keepAlive, Buffer& out) {
    out.retrieveAll();
    out.append("HTTP/1.1 " + std::to_string(code) + " " + StatusText_(code) + "\r\n");
    out.append("Content-Type: " + contentType + "\r\n");
    out.append("Content-Length: " + std::to_string(body.size()) + "\r\n");
    if(keepAlive) {
        out.append("Connection: keep-alive\r\n");
    } else {
        out.append("Connection: close\r\n");
    }
    out.append("\r\n");
    out.append(body);
}

std::string Router::StatusText_(int code) {
    switch(code) {
    case 200:
        return "OK";
    case 400:
        return "Bad Request";
    case 401:
        return "Unauthorized";
    case 404:
        return "Not Found";
    case 409:
        return "Conflict";
    case 500:
        return "Internal Server Error";
    default:
        return "OK";
    }
}
