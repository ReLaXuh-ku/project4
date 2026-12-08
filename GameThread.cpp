#include "GameThread.h"

#include "Game.h"
#include "GameEventLog.h"
#include "GameFacade.h"
#include "Laboratory.h"
#include "LogErrorReporter.h"
#include "Worker.h"

#include <iostream>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace
{
    using ProcessSnapshot = std::vector<std::pair<int, std::uint64_t>>;

    ProcessSnapshot snapshot_workers(Game& game)
    {
        ProcessSnapshot snapshot;
        for (int id : game.get_unit_ids())
        {
            std::shared_ptr<Worker> worker =
                std::dynamic_pointer_cast<Worker>(game.get_unit(id));
            if (worker != nullptr && worker->is_alive() && worker->is_busy())
            {
                snapshot.emplace_back(id, worker->get_task_generation());
            }
        }
        return snapshot;
    }

    ProcessSnapshot snapshot_research(Game& game)
    {
        ProcessSnapshot snapshot;
        for (int id : game.get_building_ids())
        {
            std::shared_ptr<Laboratory> lab =
                std::dynamic_pointer_cast<Laboratory>(game.get_building(id));
            if (lab != nullptr && lab->is_alive() && lab->is_researching())
            {
                snapshot.emplace_back(id, lab->get_research_generation());
            }
        }
        return snapshot;
    }

    std::vector<std::string> process_timer_tick(
        Game& game,
        const ProcessSnapshot& worker_snapshot,
        const ProcessSnapshot& research_snapshot,
        bool& state_changed)
    {
        std::vector<std::string> notifications;

        for (const auto& entry : worker_snapshot)
        {
            const int unit_id = entry.first;
            std::shared_ptr<Worker> worker =
                std::dynamic_pointer_cast<Worker>(game.get_unit(unit_id));
            if (worker == nullptr || !worker->is_alive() || !worker->is_busy() ||
                worker->get_task_generation() != entry.second)
            {
                continue;
            }

            state_changed = game.advance_worker_task(unit_id, 1) || state_changed;
            if (!worker->is_busy())
            {
                notifications.push_back(
                    "Worker #" + std::to_string(unit_id) + " finished its task.");
            }
        }

        for (const auto& entry : research_snapshot)
        {
            const int building_id = entry.first;
            std::shared_ptr<Laboratory> laboratory =
                std::dynamic_pointer_cast<Laboratory>(
                    game.get_building(building_id));
            if (laboratory == nullptr || !laboratory->is_alive() ||
                !laboratory->is_researching() ||
                laboratory->get_research_generation() != entry.second)
            {
                continue;
            }

            state_changed = game.advance_research(building_id, 1) || state_changed;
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

        // Atomically take the commands present at the tick boundary. Commands
        // arriving after this extraction belong to the next tick.
        std::vector<CommandRequest> requests = command_queue.take_pending();
        const ProcessSnapshot worker_snapshot = snapshot_workers(game);
        const ProcessSnapshot research_snapshot = snapshot_research(game);

        // Quit stops this batch immediately; commands after it remain unexecuted.
        bool continue_running = true;
        bool state_changed = false;
        for (CommandRequest& request : requests)
        {
            std::lock_guard<std::mutex> output_lock(output_mutex);
            if (!facade.execute_command(
                std::move(request), std::cout, &state_changed))
            {
                stopping.store(true);
                continue_running = false;
                break;
            }
        }

        if (continue_running && !stopping.load())
        {
            const std::vector<std::string> notifications = process_timer_tick(
                game, worker_snapshot, research_snapshot, state_changed);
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
        }

        if (continue_running && state_changed && !stopping.load())
        {
            std::lock_guard<std::mutex> output_lock(output_mutex);
            std::cout << "\r\n";
            facade.print_current_status(std::cout);
            std::cout << "> " << std::flush;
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
