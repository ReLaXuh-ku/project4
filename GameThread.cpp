#include "GameThread.h"

#include "Game.h"
#include "GameEventLog.h"
#include "GameFacade.h"
#include "Laboratory.h"
#include "LogErrorReporter.h"
#include "Worker.h"

#include <algorithm>
#include <iostream>
#include <cstdint>
#include <memory>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <Windows.h>

namespace
{
    using ProcessSnapshot = std::vector<std::pair<int, std::uint64_t>>;

    class ConsoleStateRenderer
    {
    private:
        HANDLE output_handle;
        bool cursor_supported;
        bool has_position;
        COORD position;
        std::size_t previous_line_count;

        static std::vector<std::string> split_lines(const std::string& text)
        {
            std::vector<std::string> lines;
            std::istringstream input(text);
            std::string line;
            while (std::getline(input, line))
            {
                if (!line.empty() && line.back() == '\r')
                {
                    line.pop_back();
                }
                lines.push_back(std::move(line));
            }
            return lines;
        }

        bool write_at(COORD cursor, const std::string& line, SHORT width)
        {
            if (!SetConsoleCursorPosition(output_handle, cursor))
            {
                return false;
            }

            const DWORD available = static_cast<DWORD>(width - cursor.X);
            DWORD written = 0;
            const DWORD count = (std::min)(
                available, static_cast<DWORD>(line.size()));
            if (count != 0 && !WriteConsoleA(
                output_handle, line.data(), count, &written, nullptr))
            {
                return false;
            }

            DWORD cleared = 0;
            const DWORD clear_count = available - written;
            const COORD clear_start{
                static_cast<SHORT>(cursor.X + written), cursor.Y
            };
            return clear_count == 0 || FillConsoleOutputCharacterA(
                output_handle, ' ', clear_count, clear_start, &cleared);
        }

    public:
        ConsoleStateRenderer()
            : output_handle(GetStdHandle(STD_OUTPUT_HANDLE)),
            cursor_supported(false),
            has_position(false),
            position{},
            previous_line_count(0)
        {
            DWORD mode = 0;
            cursor_supported = output_handle != nullptr &&
                output_handle != INVALID_HANDLE_VALUE &&
                GetConsoleMode(output_handle, &mode) != 0;
        }

        void render(const std::string& text, std::ostream& fallback)
        {
            if (!cursor_supported)
            {
                fallback << text << std::flush;
                return;
            }

            fallback.flush();
            CONSOLE_SCREEN_BUFFER_INFO info{};
            if (!GetConsoleScreenBufferInfo(output_handle, &info))
            {
                cursor_supported = false;
                fallback << text << std::flush;
                return;
            }

            if (!has_position)
            {
                fallback << "\r\n" << std::flush;
                if (!GetConsoleScreenBufferInfo(output_handle, &info))
                {
                    cursor_supported = false;
                    fallback << text << std::flush;
                    return;
                }
                position = info.dwCursorPosition;
                has_position = true;
            }

            std::vector<std::string> lines = split_lines(text);
            const SHORT width = info.dwSize.X;
            const SHORT available_width = static_cast<SHORT>(width - position.X);
            if (available_width <= 0)
            {
                cursor_supported = false;
                fallback << text << std::flush;
                return;
            }

            std::vector<std::string> wrapped_lines;
            for (const std::string& line : lines)
            {
                if (line.empty())
                {
                    wrapped_lines.emplace_back();
                    continue;
                }
                for (std::size_t offset = 0; offset < line.size();
                    offset += static_cast<std::size_t>(available_width))
                {
                    wrapped_lines.push_back(line.substr(
                        offset, static_cast<std::size_t>(available_width)));
                }
            }
            if (wrapped_lines.empty())
            {
                wrapped_lines.emplace_back();
            }

            const LONG height_delta = static_cast<LONG>(wrapped_lines.size()) -
                static_cast<LONG>(previous_line_count);
            COORD restore_cursor = info.dwCursorPosition;
            const LONG old_end = static_cast<LONG>(position.Y) +
                static_cast<LONG>(previous_line_count);

            const bool first_render = previous_line_count == 0;
            if (first_render)
            {
                const LONG first_end = static_cast<LONG>(position.Y) +
                    static_cast<LONG>(wrapped_lines.size());
                if (first_end >= info.dwSize.Y)
                {
                    cursor_supported = false;
                    fallback << text << std::flush;
                    return;
                }
                restore_cursor = COORD{
                    position.X, static_cast<SHORT>(first_end)
                };
            }

            if (previous_line_count != 0 && height_delta != 0)
            {
                const LONG source_top = old_end;
                const LONG shifted_top = source_top + height_delta;
                if (source_top >= 0 && source_top < info.dwSize.Y &&
                    shifted_top >= 0 && shifted_top < info.dwSize.Y)
                {
                    SMALL_RECT source{
                        0, static_cast<SHORT>(source_top),
                        static_cast<SHORT>(info.dwSize.X - 1),
                        static_cast<SHORT>(info.dwSize.Y - 1)
                    };
                    CHAR_INFO fill{};
                    fill.Char.AsciiChar = ' ';
                    fill.Attributes = info.wAttributes;
                    if (!ScrollConsoleScreenBufferA(
                        output_handle, &source, nullptr,
                        COORD{ 0, static_cast<SHORT>(shifted_top) }, &fill))
                    {
                        cursor_supported = false;
                        fallback << text << std::flush;
                        return;
                    }
                    if (restore_cursor.Y >= source_top)
                    {
                        restore_cursor.Y = static_cast<SHORT>(
                            restore_cursor.Y + height_delta);
                    }
                }
                else if (height_delta > 0)
                {
                    cursor_supported = false;
                    fallback << text << std::flush;
                    return;
                }
            }

            bool success = true;
            for (std::size_t index = 0; index < wrapped_lines.size(); ++index)
            {
                const LONG row = static_cast<LONG>(position.Y) +
                    static_cast<LONG>(index);
                if (row >= info.dwSize.Y || !write_at(
                    COORD{ position.X, static_cast<SHORT>(row) },
                    wrapped_lines[index], width))
                {
                    success = false;
                    break;
                }
            }
            if (!success)
            {
                cursor_supported = false;
                fallback << text << std::flush;
                return;
            }

            previous_line_count = wrapped_lines.size();
            if (!SetConsoleCursorPosition(output_handle, restore_cursor))
            {
                cursor_supported = false;
                fallback << text << std::flush;
                return;
            }
            if (first_render)
            {
                DWORD prompt_written = 0;
                if (!WriteConsoleA(output_handle, "> ", 2,
                    &prompt_written, nullptr))
                {
                    cursor_supported = false;
                    fallback << text << std::flush;
                }
            }
        }
    };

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
    ConsoleStateRenderer state_renderer;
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
        bool status_requested = false;
        for (CommandRequest& request : requests)
        {
            std::lock_guard<std::mutex> output_lock(output_mutex);
            if (!facade.execute_command(
                std::move(request), std::cout, &state_changed,
                &status_requested))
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

        if (status_requested ||
            (continue_running && state_changed && !stopping.load()))
        {
            std::lock_guard<std::mutex> output_lock(output_mutex);
            std::ostringstream state_output;
            facade.print_current_status(state_output);
            state_renderer.render(state_output.str(), std::cout);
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
