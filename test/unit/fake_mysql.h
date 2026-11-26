#ifndef WEBSERVER_TEST_FAKE_MYSQL_H
#define WEBSERVER_TEST_FAKE_MYSQL_H

#include <mysql/mysql.h>

#include <vector>

// Controllable stand-in for the libmysqlclient symbols SqlConnPool and
// MySqlResult call. unit_tests links this file instead of libmysqlclient.

namespace fake_mysql {

void Reset();

// The next `limit` mysql_real_connect calls succeed. A negative limit
// means every connect succeeds.
void SetConnectSuccessLimit(int limit);

// The next `count` mysql_init calls return nullptr.
void SetInitFailureCount(int count);

int LiveCount();
int CloseCount();
int DoubleCloseCount();
int InitCount();
int ConnectAttemptCount();
int ConnectSuccessCount();
bool IsLive(MYSQL* handle);

int LiveResultCount();
int FreeResultCount();
int DoubleFreeResultCount();

// Builds a MYSQL_RES whose mysql_fetch_row walks `rows` once.
MYSQL_RES* MakeResult(const std::vector<std::vector<const char*>>& rows);

} // namespace fake_mysql

#endif
