#include <conio.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "Game.h"
#include "GameEventLog.h"
#include "GameFacade.h"
#include "Laboratory.h"
#include "TaskScheduler.h"
#include "Worker.h"

namespace
{
    bool has_active_timed_tasks(Game& game)
    {
        for (int unit_id : game.get_unit_ids())
        {
            std::shared_ptr<Worker> worker =
                std::dynamic_pointer_cast<Worker>(game.get_unit(unit_id));

            if (worker != nullptr && worker->is_alive() && worker->is_busy())
            {
                return true;
            }
        }

        for (int building_id : game.get_building_ids())
        {
            std::shared_ptr<Laboratory> laboratory =
                std::dynamic_pointer_cast<Laboratory>(
                    game.get_building(building_id)
                );

            if (laboratory != nullptr && laboratory->is_alive() &&
                laboratory->is_researching())
            {
                return true;
            }
        }

        return false;
    }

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
                    "Worker #" + std::to_string(unit_id) + " finished its task."
                );
            }
        }

        for (int building_id : game.get_building_ids())
        {
            std::shared_ptr<Laboratory> laboratory =
                std::dynamic_pointer_cast<Laboratory>(
                    game.get_building(building_id)
                );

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
                    " finished its research."
                );
            }
        }

        return notifications;
    }
}

int main()
{
    Game game;
    std::shared_ptr<GameEventLog> event_log =
        std::make_shared<GameEventLog>();

    if (!game.subscribe_observer(event_log))
    {
        std::cerr << "Could not subscribe the event log.\n";
        return 1;
    }

    const int player_base_id = game.create_base(COORD{ 1, 1 }, true);
    const int enemy_base_id = game.create_base(COORD{ 18, 18 }, false);

    if (player_base_id <= 0 || enemy_base_id <= 0)
    {
        std::cerr << "Could not initialize both bases on the field.\n";
        return 1;
    }

    GameFacade facade(game, event_log);
    TaskScheduler scheduler;

    std::cout << "Strategy game demo. Player base ID: " << player_base_id
        << ", enemy base ID: " << enemy_base_id << ".\n";
    facade.execute_line("help", std::cout);
    facade.execute_line("status", std::cout);

    std::atomic<bool> input_stopping(false);
    std::mutex input_wait_mutex;
    std::condition_variable input_wait_condition;
    std::thread input_thread([&]()
        {
            while (!input_stopping.load())
            {
                if (_kbhit())
                {
                    scheduler.post_key_input(_getch());
                    continue;
                }

                std::unique_lock<std::mutex> lock(input_wait_mutex);
                input_wait_condition.wait_for(
                    lock,
                    std::chrono::milliseconds(20),
                    [&]() { return input_stopping.load(); }
                );
            }
        });

    std::string input_line;
    bool running = true;
    const auto print_prompt = [&]()
        {
            std::cout << "> " << input_line << std::flush;
        };

    print_prompt();
    while (running)
    {
        SchedulerMessage message{};
        if (!scheduler.wait_pop(message))
        {
            break;
        }

        if (message.type == SchedulerMessageType::tick)
        {
            const std::vector<std::string> notifications =
                process_timer_tick(game);
            scheduler.set_active(has_active_timed_tasks(game));

            if (!notifications.empty())
            {
                std::cout << "\r\n";
                for (const std::string& notification : notifications)
                {
                    std::cout << notification << '\n';
                }
                print_prompt();
            }

            continue;
        }

        const int key = message.key;
        if (key == '\r')
        {
            std::cout << "\r\n";
            if (input_line == "quit" || input_line == "exit")
            {
                running = false;
                continue;
            }

            if (!input_line.empty())
            {
                facade.execute_line(input_line, std::cout);
            }

            input_line.clear();
            scheduler.set_active(has_active_timed_tasks(game));
            print_prompt();
        }
        else if (key == '\b')
        {
            if (!input_line.empty())
            {
                input_line.pop_back();
                std::cout << "\b \b" << std::flush;
            }
        }
        else if (key == 3 || key == 27)
        {
            running = false;
        }
        else if (key >= 32 && key <= 126)
        {
            input_line.push_back(static_cast<char>(key));
            std::cout << static_cast<char>(key) << std::flush;
        }
    }

    input_stopping.store(true);
    input_wait_condition.notify_all();
    if (input_thread.joinable())
    {
        input_thread.join();
    }

    scheduler.stop();
    return 0;
}
