#include "Synthwave.h"

int main(int argc, char* argv[])
{
	bool running = true;

	SDL_SetAppMetadata("Synthwave", "0.0.1", "SynthID"); //TODO should come from a config file.

	flecs::world ecs;

	Logger logger; //sets all log categories to SDL_LOG_PRIORITY_INFO.

	Phases phases(ecs);

	TimeManager time(ecs);

	InputManager inputManager(ecs);

	Renderer renderer(ecs);

	Physics physics(ecs);

	TransformPropagation transformPropagation(ecs);

	AiSystems aiSystems(ecs);

	AssetLibrary assetLib(ecs);
	AssetManager assetManager(ecs, assetLib.manifest);

	MenuSystem menuSys(ecs);

	Serializer serializer(ecs);

	Editor editor(ecs);

	StateManager stateManager(ecs, renderer, physics, serializer, menuSys, editor, time, running);

	EntityCreator entityCreator(ecs);

	GameplaySystems gameplay(ecs); // Engine level gameplay frameworks
	ecs.import<GameModule>(); // All the game code gets imported here

	stateManager.init();

	//Keeps track of all rendered frames (separate from ecs frame)
	ecs.component<FrameCounter>().add(flecs::Singleton);
	ecs.set<FrameCounter>({});
	uint64_t& frameCounter = ecs.get_mut<FrameCounter>().count;


	LogSynth(LOG_APP,"Initializing Simulation 🤖");

	while (running) {

		//OPTICK_FRAME("MainThread");
		inputManager.accumulateInput();

		time.tick();
		while (time.accumulator >= timeStep) {

			
			ecs.progress(); //All systems except draw calls happen here.

			time.accumulator -= timeStep;
		}
		
		frameCounter++;
		renderer.drawAll();

	}
	LogSynth(LOG_APP, "Goodbye!");
	return 0;
}
