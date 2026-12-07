#pragma once

#include "Command.h"
#include "ResourceCost.h"

class Game;
enum class BuildingType;

class BuildBuildingCommand : public Command {
private:
    Game& game;
    BuildingType building_type;
    int worker_id;
    int target_x;
    int target_y;
    ResourceCost cost;
    int required_work;

public:
    BuildBuildingCommand(
        Game& game,
        BuildingType building_type,
        int worker_id,
        int target_x,
        int target_y,
        int wood_cost,
        int stone_cost,
        int required_work
    );

    bool execute() override;
};
