module;

#include <flecs.h>

export module GameMain;

//export import All Game specific modules below

export import ActorBehaviors;
export import SensorBehaviors;


export struct GameModule {


	GameModule(flecs::world& ecs) {

		ecs.module<GameModule>("Game");

		Scripts::RegisterRagdollObserver(ecs);
	}
};

