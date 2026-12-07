#pragma once

#include <memory>
#include <ostream>
#include <string>

#include "CommandChain.h"
#include "CommandHistory.h"
#include "LoggingProxy.h"

class Game;
class GameEventLog;

class GameFacade
{
private:
    Game& game;
    std::shared_ptr<GameEventLog> event_log;
    CommandChain command_chain;
    CommandHistory command_history;
    std::shared_ptr<LoggingProxy> logging_proxy;

    void print_help(std::ostream& output) const;
    void print_status(std::ostream& output) const;

public:
    GameFacade(Game& game, std::shared_ptr<GameEventLog> event_log);

    bool execute_line(const std::string& line, std::ostream& output);

    std::size_t get_history_size() const;
};
