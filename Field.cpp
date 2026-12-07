#include "Field.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <limits>
#include <queue>
#include <utility>
#include <vector>

#include "Unit.h"
#include "Building.h"
#include "NeutralObject.h"

namespace
{
    constexpr std::array<COORD, 4> directions =
    {
        COORD{ 0, -1 }, // вверх
        COORD{ 1, 0 },  // вправо
        COORD{ 0, 1 },  // вниз
        COORD{ -1, 0 }  // влево
    };

    int get_manhattan_distance(COORD first, COORD second)
    {
        return
            std::abs(static_cast<int>(first.X) - second.X) +
            std::abs(static_cast<int>(first.Y) - second.Y);
    }

    bool are_equal(COORD first, COORD second)
    {
        return first.X == second.X &&
            first.Y == second.Y;
    }
}

Field::Field()
    : Field(default_width, default_height)
{
}

Field::Field(int width, int height)
    : width(width > 0 ? width : default_width),
    height(height > 0 ? height : default_height),
    grid()
{
    const int max_dimension =
        static_cast<int>((std::numeric_limits<SHORT>::max)()) + 1;

    if (this->width > max_dimension ||
        this->height > max_dimension)
    {
        this->width = default_width;
        this->height = default_height;
    }

    grid.reserve(this->height);

    for (int y = 0; y < this->height; ++y)
    {
        std::vector<FieldCell> row;
        row.reserve(this->width);

        for (int x = 0; x < this->width; ++x)
        {
            row.emplace_back(
                COORD{
                    static_cast<SHORT>(x),
                    static_cast<SHORT>(y)
                }
            );
        }

        grid.push_back(std::move(row));
    }
}

bool Field::is_inside(COORD position) const
{
    return position.X >= 0 &&
        position.Y >= 0 &&
        position.X < width &&
        position.Y < height;
}

int Field::get_width() const
{
    return width;
}

int Field::get_height() const
{
    return height;
}

bool Field::is_valid_position(COORD position) const
{
    return is_inside(position);
}

FieldCell* Field::get_cell(COORD position)
{
    if (!is_inside(position))
    {
        return nullptr;
    }

    return &grid[position.Y][position.X];
}

const FieldCell* Field::get_cell(COORD position) const
{
    if (!is_inside(position))
    {
        return nullptr;
    }

    return &grid[position.Y][position.X];
}

bool Field::contains_unit(const Unit* unit) const
{
    if (unit == nullptr)
    {
        return false;
    }

    for (const auto& row : grid)
    {
        for (const FieldCell& cell : row)
        {
            if (cell.get_unit().get() == unit)
            {
                return true;
            }
        }
    }

    return false;
}

bool Field::contains_building(const Building* building) const
{
    if (building == nullptr)
    {
        return false;
    }

    for (const auto& row : grid)
    {
        for (const FieldCell& cell : row)
        {
            if (cell.get_building().get() == building)
            {
                return true;
            }
        }
    }

    return false;
}

bool Field::place_unit(
    COORD position,
    std::shared_ptr<Unit> unit
)
{
    if (unit == nullptr ||
        contains_unit(unit.get()))
    {
        return false;
    }

    FieldCell* cell = get_cell(position);

    if (cell == nullptr)
    {
        return false;
    }

    return cell->set_unit(std::move(unit));
}

bool Field::place_building(
    COORD position,
    std::shared_ptr<Building> building
)
{
    if (building == nullptr ||
        contains_building(building.get()))
    {
        return false;
    }

    FieldCell* cell = get_cell(position);

    if (cell == nullptr)
    {
        return false;
    }

    return cell->set_building(std::move(building));
}

bool Field::place_neutral_object(
    COORD position,
    std::unique_ptr<NeutralObject> object
)
{
    FieldCell* cell = get_cell(position);

    if (cell == nullptr)
    {
        return false;
    }

    return cell->set_neutral_object(std::move(object));
}

bool Field::move_unit(
    COORD start_position,
    COORD target_position
)
{
    if (!is_inside(start_position) ||
        !is_inside(target_position) ||
        are_equal(start_position, target_position))
    {
        return false;
    }

    FieldCell& start_cell =
        grid[start_position.Y][start_position.X];

    std::shared_ptr<Unit> unit = start_cell.get_unit();

    if (unit == nullptr ||
        !unit->is_alive() ||
        !are_equal(unit->get_position(), start_position))
    {
        return false;
    }

    const int speed = unit->get_speed_value();

    if (speed <= 0)
    {
        return false;
    }

    std::vector<std::vector<bool>> visited(
        height,
        std::vector<bool>(width, false)
    );

    std::vector<std::vector<COORD>> parent(
        height,
        std::vector<COORD>(
            width,
            COORD{ -1, -1 }
        )
    );

    std::queue<COORD> pending;

    pending.push(start_position);
    visited[start_position.Y][start_position.X] = true;

    COORD best_position = start_position;

    int best_distance =
        get_manhattan_distance(start_position, target_position);

    while (!pending.empty())
    {
        const COORD current = pending.front();
        pending.pop();

        if (are_equal(current, target_position))
        {
            best_position = current;
            break;
        }

        const FieldCell& current_cell =
            grid[current.Y][current.X];

        if (!current_cell.get_terrain().can_leave(*unit))
        {
            continue;
        }

        for (const COORD& direction : directions)
        {
            const int next_x = current.X + direction.X;
            const int next_y = current.Y + direction.Y;

            if (next_x < 0 || next_y < 0 ||
                next_x >= width || next_y >= height)
            {
                continue;
            }

            const COORD next_position =
            {
                static_cast<SHORT>(next_x),
                static_cast<SHORT>(next_y)
            };

            if (visited[next_y][next_x])
            {
                continue;
            }

            FieldCell& next_cell = grid[next_y][next_x];

            if (!next_cell.can_place_unit() ||
                !next_cell.get_terrain().can_enter(*unit))
            {
                continue;
            }

            visited[next_y][next_x] = true;
            parent[next_y][next_x] = current;

            pending.push(next_position);

            const int distance =
                get_manhattan_distance(
                    next_position,
                    target_position
                );

            if (distance < best_distance)
            {
                best_distance = distance;
                best_position = next_position;
            }
        }
    }

    if (are_equal(best_position, start_position))
    {
        return false;
    }

    std::vector<COORD> path;
    COORD current = best_position;

    while (!are_equal(current, start_position))
    {
        path.push_back(current);

        const COORD previous =
            parent[current.Y][current.X];

        if (previous.X < 0 || previous.Y < 0)
        {
            return false;
        }

        current = previous;
    }

    std::reverse(path.begin(), path.end());

    const std::size_t steps =
        (std::min)(
            path.size(),
            static_cast<std::size_t>(speed)
            );

    if (steps == 0)
    {
        return false;
    }

    const COORD final_position = path[steps - 1];

    FieldCell& destination_cell =
        grid[final_position.Y][final_position.X];

    if (!destination_cell.can_place_unit() ||
        !destination_cell.get_terrain().can_enter(*unit))
    {
        return false;
    }

    if (!start_cell.get_terrain().can_leave(*unit))
    {
        return false;
    }

    // Сначала обновляем координату юнита, чтобы она совпадала
    // с координатой клетки назначения.
    unit->move_to(final_position);

    if (!are_equal(unit->get_position(), final_position))
    {
        return false;
    }

    std::shared_ptr<Unit> moving_unit =
        start_cell.remove_unit();

    if (moving_unit == nullptr)
    {
        unit->move_to(start_position);
        start_cell.set_unit(unit);
        return false;
    }

    if (!destination_cell.set_unit(moving_unit))
    {
        moving_unit->move_to(start_position);
        start_cell.set_unit(std::move(moving_unit));
        return false;
    }

    return true;
}
