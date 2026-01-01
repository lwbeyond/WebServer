/*
 * Simple HTTP router for API endpoints.
 */
#ifndef HTTP_ROUTER_H
#define HTTP_ROUTER_H

#include <functional>
#include <string>
#include <unordered_map>

#include "../buffer/buffer.h"
#include "httprequest.h"

class Router {
public:
    using Handler = std::function<void(const HttpRequest&, std::string& body, int& code, std::string& contentType)>;

    void Register(const std::string& path, Handler handler);
    bool Route(const HttpRequest& request, Buffer& out, bool keepAlive) const;
    void RegisterDefaultRoutes();

private:
    std::unordered_map<std::string, Handler> handlers_;
    static void BuildResponse_(int code, const std::string& contentType,
                               const std::string& body, bool keepAlive, Buffer& out);
    static std::string StatusText_(int code);
};

#endif
