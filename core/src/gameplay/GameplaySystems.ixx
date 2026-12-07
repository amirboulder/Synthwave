// This class exists as a place to register all reuseable gameplay system such Player or RagdollController systems.

module;

#include <flecs.h>

export module GameplaySystems;

import Logger;
import Player;
import RagdollController;


export class GameplaySystems {

public:

	GameplaySystems(flecs::world& ecs)
	{
		registerSystems(ecs);

		LogSuccess(LOG_Gameplay, "Gameplay Systems Initialized");
	}


	void registerSystems(flecs::world& ecs) {

		ecs.import<PlayerSystems>();
		ecs.import<RagdollController>();

	}
};
