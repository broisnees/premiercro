#pragma once

#include <QStringList>

// `a1edit mcp` and `a1edit run`: the command registry from the command line.
namespace agentcli {
int mcp(QStringList args);
int run(QStringList args, bool json);
}
