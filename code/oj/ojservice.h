/*
 * Mini OJ service helpers.
 */
#ifndef OJSERVICE_H
#define OJSERVICE_H

#include <string>
#include <vector>

struct ProblemSummary {
    int id;
    std::string title;
};

struct ProblemDetail {
    int id;
    std::string title;
    std::string description;
    std::string inputExample;
    std::string outputExample;
};

struct OjResult {
    std::string status;
    std::string detail;
    int runtimeMs;
};

struct UserAuthResult {
    bool ok;
    std::string status;
    std::string detail;
    std::string username;
};

class OjService {
public:
    static UserAuthResult RegisterUser(const std::string& username, const std::string& password);
    static UserAuthResult LoginUser(const std::string& username, const std::string& password);
    static bool ListProblems(std::vector<ProblemSummary>& out);
    static bool GetProblem(int id, ProblemDetail& out);
    static OjResult Evaluate(const std::string& username, int problemId, const std::string& code);
};

#endif
