#include "GameThread.h"

#include "Game.h"
#include "GameEventLog.h"
#include "GameFacade.h"
#include "Laboratory.h"
#include "LogErrorReporter.h"
#include "Worker.h"

#include <iostream>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    std::vector<std::string> process_timer_tick(Game& game)
    {
        std::vector<std::string> notifications;

        for (int unit_id : game.get_unit_ids())
        {
            std::shared_ptr<Worker> worker =
                std::dynamic_pointer_cast<Worker>(game.get_unit(unit_id));
            if (worker == nullptr || !worker->is_alive() || !worker->is_busy())
            {
                continue;
            }

            game.advance_worker_task(unit_id, 1);
            if (!worker->is_busy())
            {
                notifications.push_back(
                    "Worker #" + std::to_string(unit_id) + " finished its task.");
            }
        }

        for (int building_id : game.get_building_ids())
        {
            std::shared_ptr<Laboratory> laboratory =
                std::dynamic_pointer_cast<Laboratory>(
                    game.get_building(building_id));
            if (laboratory == nullptr || !laboratory->is_alive() ||
                !laboratory->is_researching())
            {
                continue;
            }

            game.advance_research(building_id, 1);
            if (!laboratory->is_researching())
            {
                notifications.push_back(
                    "Laboratory #" + std::to_string(building_id) +
                    " finished its research.");
            }
        }

        return notifications;
    }
}

GameThread::GameThread(
    Game& game,
    GameFacade& facade,
    std::shared_ptr<GameEventLog> event_log,
    ThreadSafeQueue<CommandRequest>& command_queue,
    std::mutex& output_mutex,
    std::chrono::milliseconds tick_interval
)
    : game(game),
    facade(facade),
    event_log(std::move(event_log)),
    command_queue(command_queue),
    output_mutex(output_mutex),
    tick_interval(tick_interval.count() > 0
        ? tick_interval : std::chrono::milliseconds(1000)),
    tick_mutex(),
    tick_condition(),
    stopping(false),
    initialization_succeeded(false),
    worker()
{
}

GameThread::~GameThread()
{
    stop();
}

void GameThread::start()
{
    if (!worker.joinable())
    {
        worker = std::thread(&GameThread::run, this);
    }
}

void GameThread::join()
{
    if (worker.joinable())
    {
        worker.join();
    }
}

void GameThread::stop()
{
    stopping.store(true);
    tick_condition.notify_all();
    join();
}

void GameThread::notify_command_arrival()
{
    // The wait predicate ignores queue activity, so this cannot advance a tick.
    tick_condition.notify_all();
}

bool GameThread::was_initialized() const
{
    return initialization_succeeded.load();
}

void GameThread::run()
{
    try
    {
    if (event_log == nullptr || !game.subscribe_observer(event_log))
    {
        std::lock_guard<std::mutex> output_lock(output_mutex);
        std::cout << "Could not subscribe the event log.\n";
        command_queue.close();
        return;
    }

    const int player_base_id = game.create_base(COORD{ 1, 1 }, true);
    const int enemy_base_id = game.create_base(COORD{ 18, 18 }, false);
    if (player_base_id <= 0 || enemy_base_id <= 0)
    {
        std::lock_guard<std::mutex> output_lock(output_mutex);
        std::cout << "Could not initialize both bases on the field.\n";
        command_queue.close();
        return;
    }
    initialization_succeeded.store(true);
    {
        std::lock_guard<std::mutex> output_lock(output_mutex);
        std::cout << "Strategy game demo. Player base ID: " << player_base_id
            << ", enemy base ID: " << enemy_base_id << ".\n";
    }

    auto next_tick = std::chrono::steady_clock::now() + tick_interval;
    std::unique_lock<std::mutex> tick_lock(tick_mutex);

    while (!stopping.load())
    {
        tick_condition.wait_until(
            tick_lock,
            next_tick,
            [this]() { return stopping.load(); });
        if (stopping.load())
        {
            break;
        }

        tick_lock.unlock();

        // Existing timed work advances once per one-second tick. Running this
        // before queued commands prevents a newly started task advancing early.
        const std::vector<std::string> notifications = process_timer_tick(game);
        if (!notifications.empty())
        {
            std::lock_guard<std::mutex> output_lock(output_mutex);
            std::cout << "\r\n";
            for (const std::string& notification : notifications)
            {
                std::cout << notification << '\n';
            }
            std::cout << "> " << std::flush;
        }

        CommandRequest request;
        while (!stopping.load() && command_queue.try_pop(request))
        {
            std::lock_guard<std::mutex> output_lock(output_mutex);
            if (!facade.execute_command(std::move(request), std::cout))
            {
                stopping.store(true);
                break;
            }
        }

        if (!stopping.load() && command_queue.is_closed_and_empty())
        {
            stopping.store(true);
        }

        tick_lock.lock();
        next_tick = std::chrono::steady_clock::now() + tick_interval;
    }
    }
    catch (const std::exception& error)
    {
        report_log_error("GameThread", error.what());
        command_queue.close();
        stopping.store(true);
    }
    catch (...)
    {
        report_log_error("GameThread", "unexpected game thread exception");
        command_queue.close();
        stopping.store(true);
    }
}
