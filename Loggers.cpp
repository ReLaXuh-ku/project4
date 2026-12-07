#include "Loggers.h"
#include "LogFormatters.h"
#include "LogErrorReporter.h"
#include <exception>
#include <stdexcept>
#include <utility>
ConsoleLogger::ConsoleLogger(std::ostream& output) : formatter(std::make_shared<TextFormatter>()), output(output) {}
void ConsoleLogger::log(const LogEvent& event)
{
    try
    {
        std::lock_guard<std::mutex> lock(mutex);
        output << formatter->format(event) << '\n';
        output.flush();
        if (!output)
        {
            report_log_error("ConsoleLogger", "failed to write to console stream");
        }
    }
    catch (const std::exception& error)
    {
        report_log_error("ConsoleLogger", error.what());
    }
    catch (...)
    {
        report_log_error("ConsoleLogger", "unknown write or formatter exception");
    }
}
void ConsoleLogger::set_formatter(std::shared_ptr<ILogFormatter> value)
{
    if (!value) throw std::invalid_argument("Formatter cannot be null");
    std::lock_guard<std::mutex> lock(mutex); formatter = std::move(value);
}
FileLogger::FileLogger(const std::string& path) : formatter(std::make_shared<TextFormatter>()), output(path, std::ios::out | std::ios::app)
{
    if (!output.is_open())
    {
        report_log_error("FileLogger", "could not open configured log file");
        throw std::runtime_error("Could not open log file: " + path);
    }
}
void FileLogger::log(const LogEvent& event)
{
    try
    {
        std::lock_guard<std::mutex> lock(mutex);
        output << formatter->format(event) << '\n';
        output.flush();
        if (!output)
        {
            report_log_error("FileLogger", "failed to write log file");
        }
    }
    catch (const std::exception& error)
    {
        report_log_error("FileLogger", error.what());
    }
    catch (...)
    {
        report_log_error("FileLogger", "unknown write or formatter exception");
    }
}
void FileLogger::set_formatter(std::shared_ptr<ILogFormatter> value)
{
    if (!value) throw std::invalid_argument("Formatter cannot be null");
    std::lock_guard<std::mutex> lock(mutex); formatter = std::move(value);
}
