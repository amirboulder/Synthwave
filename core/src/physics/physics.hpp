#pragma once


// Disable common warnings triggered by Jolt, you can use JPH_SUPPRESS_WARNING_PUSH / JPH_SUPPRESS_WARNING_POP to store and restore the warning state
JPH_SUPPRESS_WARNINGS

// All Jolt symbols are in the JPH namespace
using namespace JPH;

// If you want your code to compile using single or double precision write 0.0_r to get a Real value that compiles to double or float depending if JPH_DOUBLE_PRECISION is XX or not.
using namespace JPH::literals;


// Each broadphase layer results in a separate bounding volume tree in the broad phase. You at least want to have
// a layer for non-moving and moving objects to avoid having to update a tree full of static objects every frame.
// You can have a 1-on-1 mapping between object layers and broadphase layers (like in this case) but if you have
// many object layers you'll be creating many broad phase trees, which is not efficient. If you want to fine tune
// your broadphase layers define JPH_TRACK_BROADPHASE_STATS and look at the stats reported on the TTY.
namespace BroadPhaseLayers
{
	static constexpr JPH::BroadPhaseLayer NON_MOVING(0);
	static constexpr JPH::BroadPhaseLayer MOVING(1);
	static constexpr JPH::uint NUM_LAYERS(2);
};

#include "debugRenderer.hpp"


// Callback for traces, connect this to your own trace function if you have one
static void TraceImpl(const char* inFMT, ...)
{
	// Format the message
	va_list list;
	va_start(list, inFMT);
	char buffer[1024];
	vsnprintf(buffer, sizeof(buffer), inFMT, list);
	va_end(list);

	// Print to the TTY
	std::cout << buffer << '\n';
}

#ifdef JPH_ENABLE_ASSERTS

// Callback for asserts, connect this to your own assert handler if you have one
static bool AssertFailedImpl(const char* inExpression, const char* inMessage, const char* inFile, uint inLine)
{
	// Print to the TTY
	std::cout << inFile << ":" << inLine << ": (" << inExpression << ") " << (inMessage != nullptr ? inMessage : "") << '\n';

	// Breakpoint
	return true;
};

#endif // JPH_ENABLE_ASSERTS



/// Class that determines if two object layers can collide
class ObjectLayerPairFilterImpl : public ObjectLayerPairFilter
{
public:
	virtual bool					ShouldCollide(ObjectLayer inObject1, ObjectLayer inObject2) const override
	{
		switch (inObject1)
		{
		case Layers::NON_MOVING:
			return inObject2 == Layers::MOVING || inObject2 == Layers::CHARACTER_ANCHOR;
		case Layers::Sensors:
			return inObject2 == Layers::MOVING; // Sensors only collides with moving
		case Layers::CHARACTER_ANCHOR:
			return inObject2 == Layers::NON_MOVING;
		case Layers::MOVING:
			return inObject2 != Layers::CHARACTER_ANCHOR;
		default:
			JPH_ASSERT(false);
			return false;
		}
	}
};





// BroadPhaseLayerInterface implementation
// This defines a mapping between object and broadphase layers.
class BPLayerInterfaceImpl final : public BroadPhaseLayerInterface
{
public:
	BPLayerInterfaceImpl()
	{
		// Create a mapping table from object to broad phase layer
		mObjectToBroadPhase[Layers::NON_MOVING] = BroadPhaseLayers::NON_MOVING;
		mObjectToBroadPhase[Layers::Sensors] = BroadPhaseLayers::NON_MOVING;
		mObjectToBroadPhase[Layers::CHARACTER_ANCHOR] = BroadPhaseLayers::NON_MOVING;
		mObjectToBroadPhase[Layers::MOVING] = BroadPhaseLayers::MOVING;
	}

	virtual uint					GetNumBroadPhaseLayers() const override
	{
		return BroadPhaseLayers::NUM_LAYERS;
	}

	virtual BroadPhaseLayer			GetBroadPhaseLayer(ObjectLayer inLayer) const override
	{
		JPH_ASSERT(inLayer < Layers::NUM_LAYERS);
		return mObjectToBroadPhase[inLayer];
	}

#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
	virtual const char* GetBroadPhaseLayerName(BroadPhaseLayer inLayer) const override
	{
		switch ((BroadPhaseLayer::Type)inLayer)
		{
		case (BroadPhaseLayer::Type)BroadPhaseLayers::NON_MOVING:	return "NON_MOVING";
		case (BroadPhaseLayer::Type)BroadPhaseLayers::MOVING:		return "MOVING";
		default:													JPH_ASSERT(false); return "INVALID";
		}
	}
#endif // JPH_EXTERNAL_PROFILE || JPH_PROFILE_ENABLED

private:
	BroadPhaseLayer					mObjectToBroadPhase[Layers::NUM_LAYERS];
};

/// Class that determines if an object layer can collide with a broadphase layer
class ObjectVsBroadPhaseLayerFilterImpl : public ObjectVsBroadPhaseLayerFilter
{
public:
	virtual bool				ShouldCollide(ObjectLayer inLayer1, BroadPhaseLayer inLayer2) const override
	{
		switch (inLayer1)
		{
		case Layers::NON_MOVING:
			return inLayer2 == BroadPhaseLayers::MOVING;
		case Layers::Sensors:
			return inLayer2 == BroadPhaseLayers::MOVING;
		case Layers::CHARACTER_ANCHOR:
			return inLayer2 == BroadPhaseLayers::NON_MOVING;
		case Layers::MOVING:
			return true;
		default:
			JPH_ASSERT(false);
			return false;
		}
	}
};


class MyContactListener : public JPH::ContactListener
{
public:

	flecs::world& ecs;

	std::mutex queueMutex;

	std::queue<ContactData> contactQueue;

	const bool& frameAlternator;

	MyContactListener(flecs::world& ecs, const bool& frameAlternator)
		:ecs(ecs), frameAlternator(frameAlternator)
	{	

	}

	// See: ContactListener
	virtual ValidateResult	OnContactValidate(const Body& inBody1, const Body& inBody2, RVec3Arg inBaseOffset, const CollideShapeResult& inCollisionResult) override
	{
		//cout << "Contact validate callback" << endl;

		// Allows you to ignore a contact before it is created (using layers to not make objects collide is cheaper!)
		return ValidateResult::AcceptAllContactsForThisBodyPair;
	}

	//Check if either body's entity has a ContactDataList if so queue up a ContactData to be added to it after physicsUpdate
	virtual void OnContactAdded(const Body& inBody1, const Body& inBody2, const ContactManifold& inManifold, ContactSettings& ioSettings) override
	{
		flecs::entity e1(ecs, (flecs::entity_t)inBody1.GetUserData());
		flecs::entity e2(ecs, (flecs::entity_t)inBody2.GetUserData());

		if (!e1 || !e2) {
			return;
		}

		//// Lets not keep track of different phyiscs bodies contacts with each other (FOR NOW)
		//if (e1 == e2) {
		//	return;
		//}

		bool e1Has = e1.has<ContactDataList>();
		bool e2Has = e2.has<ContactDataList>();

		// If neither entity cares about this event, exit early without touching the lock
		if (!e1Has && !e2Has) {
			return;
		}

		//Calculate collision response
		JPH::CollisionEstimationResult result;
		JPH::EstimateCollisionResponse(inBody1, inBody2, inManifold, result, ioSettings.mCombinedFriction, ioSettings.mCombinedRestitution);

		float impulse = 0.0f;
		if (result.mImpulses.size() > 0)
			impulse = result.mImpulses[0].mContactImpulse;

		// Lock once for all pushes in this callback invocation
		std::lock_guard<std::mutex> lock(queueMutex);

		if (e1Has)
		{
			

			ContactData contactData = {
				.selfEntity = e1,
				.otherEntity = e2,
				.selfBodyID = inBody1.GetID(),
				.otherBodyID = inBody2.GetID(),
				.impulse = impulse,
				.penetrationDepth = inManifold.mPenetrationDepth,
				.contactPointsData = populateContactPointsData(inManifold, true),
				.baseOffset = inManifold.mBaseOffset,
				.normal = inManifold.mWorldSpaceNormal,
				.selfLinearVelocity = result.mLinearVelocity1,
				.otherLinearVelocity = result.mLinearVelocity2,
				.selfAngularVelocity = result.mAngularVelocity1,
				.otherAngularVelocity = result.mAngularVelocity2,
				.phase = ContactPhase::Added,
				.frameStamp = frameAlternator,
			};

			contactQueue.push(contactData);
		}

		if (e2Has)
		{	
			ContactData contactData = {
				.selfEntity = e2,
				.otherEntity = e1,
				.selfBodyID = inBody2.GetID(),
				.otherBodyID = inBody1.GetID(),
				.impulse = impulse,
				.penetrationDepth = inManifold.mPenetrationDepth,
				.contactPointsData = populateContactPointsData(inManifold, false),
				.baseOffset = inManifold.mBaseOffset,
				.normal = -inManifold.mWorldSpaceNormal, // Negate the normal
				.selfLinearVelocity = result.mLinearVelocity2,
				.otherLinearVelocity = result.mLinearVelocity1,
				.selfAngularVelocity = result.mAngularVelocity2,
				.otherAngularVelocity = result.mAngularVelocity1,
				.phase = ContactPhase::Added,
				.frameStamp = frameAlternator,
			};

			contactQueue.push(contactData);
		}
	}

	virtual void			OnContactPersisted(const Body& inBody1, const Body& inBody2, const ContactManifold& inManifold, ContactSettings& ioSettings) override
	{
		flecs::entity e1(ecs, (flecs::entity_t)inBody1.GetUserData());
		flecs::entity e2(ecs, (flecs::entity_t)inBody2.GetUserData());

		if (!e1 || !e2) {
			return;
		}

		bool e1Has = e1.has<ContactDataList>();
		bool e2Has = e2.has<ContactDataList>();

		// If neither entity cares about this event, exit early without touching the lock
		if (!e1Has && !e2Has) {
			return;
		}

		// Lock once for all pushes in this callback invocation
		std::lock_guard<std::mutex> lock(queueMutex);

		if (e1Has)
		{
			ContactData contactData = {
				.selfEntity = e1,
				.otherEntity = e2,
				.selfBodyID = inBody1.GetID(),
				.otherBodyID = inBody2.GetID(),
				.impulse = 0.0f,
				.penetrationDepth = inManifold.mPenetrationDepth,
				.contactPointsData = populateContactPointsData(inManifold, true),
				.baseOffset = inManifold.mBaseOffset,
				.normal = inManifold.mWorldSpaceNormal,
				.selfLinearVelocity = inBody1.GetLinearVelocity(), 
				.otherLinearVelocity = inBody2.GetLinearVelocity(),
				.selfAngularVelocity = inBody1.GetAngularVelocity(),
				.otherAngularVelocity = inBody2.GetAngularVelocity(),
				.phase = ContactPhase::Persisted,
				.frameStamp = frameAlternator,
			};

			contactQueue.push(contactData);

		}

		if (e2Has)
		{
			ContactData contactData = {
				.selfEntity = e2,
				.otherEntity = e1,
				.selfBodyID = inBody2.GetID(),
				.otherBodyID = inBody1.GetID(),
				.impulse = 0.0f,
				.penetrationDepth = inManifold.mPenetrationDepth,
				.contactPointsData = populateContactPointsData(inManifold, false),
				.baseOffset = inManifold.mBaseOffset,
				.normal = -inManifold.mWorldSpaceNormal, // Negate the normal
				.selfLinearVelocity = inBody2.GetLinearVelocity(),
				.otherLinearVelocity = inBody1.GetLinearVelocity(),
				.selfAngularVelocity = inBody2.GetAngularVelocity(),
				.otherAngularVelocity = inBody1.GetAngularVelocity(),
				.phase = ContactPhase::Persisted,
				.frameStamp = frameAlternator,
			};

			contactQueue.push(contactData);
		}
	}

	//Nothing to do here old contacts are removed from entitles by removeStaleContactsSys
	virtual void			OnContactRemoved(const SubShapeIDPair& inSubShapePair) override {}


	ContactPointsData populateContactPointsData(const ContactManifold& inManifold,const bool bodyOne) {

		const ContactPoints& contactPoints = bodyOne ? inManifold.mRelativeContactPointsOn1 : inManifold.mRelativeContactPointsOn2;

		//Making sure Jolt still reduces contactPoints to 4 points
		assert(contactPoints.size() <= 4);

		ContactPointsData result{};

		result.numValidPoints = std::min<uint>(contactPoints.size(), 4);
		if (result.numValidPoints == 0)
			return result;

		for (size_t i = 0; i < result.numValidPoints; i++) {

			result.points[i] = inManifold.mBaseOffset + contactPoints[i];
			result.centroid += result.points[i];

		}

		result.centroid /= float(result.numValidPoints);

		return result;
	}

};

// An example activation listener
class MyBodyActivationListener : public BodyActivationListener
{
public:
	virtual void		OnBodyActivated(const BodyID& inBodyID, uint64 inBodyUserData) override
	{
		//cout << "A body got activated" << '\n';
	}

	virtual void		OnBodyDeactivated(const BodyID& inBodyID, uint64 inBodyUserData) override
	{
		//cout << "A body went to sleep" << '\n';
	}
};


class Physics {

public:

	// Create mapping table from object layer to broadphase layer
	// Note: As this is an interface, PhysicsSystem will take a reference to this so this instance needs to stay alive!
	// Also have a look at BroadPhaseLayerInterfaceTable or BroadPhaseLayerInterfaceMask for a simpler interface.
	BPLayerInterfaceImpl broad_phase_layer_interface;

	// Create class that filters object vs broadphase layers
	// Note: As this is an interface, PhysicsSystem will take a reference to this so this instance needs to stay alive!
	// Also have a look at ObjectVsBroadPhaseLayerFilterTable or ObjectVsBroadPhaseLayerFilterMask for a simpler interface.
	ObjectVsBroadPhaseLayerFilterImpl object_vs_broadphase_layer_filter;

	// Create class that filters object vs object layers
	// Note: As this is an interface, PhysicsSystem will take a reference to this so this instance needs to stay alive!
	// Also have a look at ObjectLayerPairFilterTable or ObjectLayerPairFilterMask for a simpler interface.
	ObjectLayerPairFilterImpl object_vs_object_layer_filter;

	// A body activation listener gets notified when bodies activate and go to sleep
	// Note that this is called from a job so whatever you do here needs to be thread safe.
	// Registering one is entirely optional.
	MyBodyActivationListener body_activation_listener;

	// A contact listener gets notified when bodies (are about to) collide, and when they separate again.
	// Note that this is called from a job so whatever you do here needs to be thread safe.
	// Registering one is entirely optional.
	MyContactListener contact_listener;

	PhysicsSystem physicsSystem;

	// The main way to interact with the bodies in the physics system is through the body interface. There is a locking and a non-locking
	// variant of this. We're going to use the locking version (even though we're not planning to access bodies from multiple threads)
	BodyInterface& bodyInterface;

	// If you take larger steps than 1 / 60th of a second you need to do multiple collision steps in order to keep the simulation stable. Do 1 collision step per 1 / 60th of a second (round up).
	const int cCollisionSteps = 1;

	// Alternates between true and false on everyPhysics step
	//Used to remove ContactData from last frame
	bool frameAlternator = true;

	// We need a temp allocator for temporary allocations during the physics update. We're
	// pre-allocating 10 MB to avoid having to do allocations during the physics update.
	// B.t.w. 10 MB is way too much for this example but it is a typical value you can use.
	// If you don't want to pre-allocate you can also use TempAllocatorMalloc to fall back to
	// malloc / free.
	TempAllocatorImpl* temp_allocator;

	JobSystemThreadPool* job_system;

	flecs::world& ecs;

	flecs::system updateSys;
	flecs::system syncSys;
	flecs::system removeStaleContactsSys;


	Physics(flecs::world& ecs)
		: broad_phase_layer_interface(),
		object_vs_broadphase_layer_filter(),
		object_vs_object_layer_filter(),
		body_activation_listener(),
		contact_listener(ecs, frameAlternator),
		physicsSystem(),
		bodyInterface(physicsSystem.GetBodyInterface()),
		ecs(ecs)

	{
		// Register allocation hook. In this example we'll just let Jolt use 
		// malloc / free but you can override these if you want (see Memory.h).
		// This needs to be done before any other Jolt function is called.
		RegisterDefaultAllocator();

		// Install trace and assert callbacks
		Trace = TraceImpl;
		JPH_IF_ENABLE_ASSERTS(AssertFailed = AssertFailedImpl;)

			// Create a factory, this class is responsible for creating instances 
			// of classes based on their name or hash and is mainly used for deserialization of saved data.
			// It is not directly used in this example but still required.
			Factory::sInstance = new Factory();

		// Register all physics types with the factory and install their collision handlers with the CollisionDispatch class.
		// If you have your own custom shape types you probably need to register their handlers with the CollisionDispatch before calling this function.
		// If you implement your own default material (PhysicsMaterial::sDefault) make sure to initialize it before this function or else this function will create one for you.
		RegisterTypes();

		temp_allocator = new TempAllocatorImpl(100 * 1024 * 1024);

		job_system = new JobSystemThreadPool(cMaxPhysicsJobs, cMaxPhysicsBarriers, thread::hardware_concurrency() - 1);


		// This is the max amount of rigid bodies that you can add to the physics system. If you try to add more you'll get an error.
		// Note: This value is low because this is a simple test. For a real project use something in the order of 65536.
		const uint cMaxBodies = 8192;

		// This determines how many mutexes to allocate to protect rigid bodies from concurrent access. Set it to 0 for the default settings.
		const uint cNumBodyMutexes = 0;

		// This is the max amount of body pairs that can be queued at any time (the broad phase will detect overlapping
		// body pairs based on their bounding boxes and will insert them into a queue for the narrowphase). If you make this buffer
		// too small the queue will fill up and the broad phase jobs will start to do narrow phase work. This is slightly less efficient.
		// Note: This value is low because this is a simple test. For a real project use something in the order of 65536.
		const uint cMaxBodyPairs = 8192;

		// This is the maximum size of the contact constraint buffer. If more contacts (collisions between bodies) are detected than this
		// number then these contacts will be ignored and bodies will start interpenetrating / fall through the world.
		// Note: This value is low because this is a simple test. For a real project use something in the order of 10240.
		const uint cMaxContactConstraints = 2048;

		
		// Now we can initialize the actual physics system.
		physicsSystem.Init(cMaxBodies, cNumBodyMutexes, cMaxBodyPairs, cMaxContactConstraints, broad_phase_layer_interface, object_vs_broadphase_layer_filter, object_vs_object_layer_filter);


		// A body activation listener gets notified when bodies activate and go to sleep
		physicsSystem.SetBodyActivationListener(&body_activation_listener);

		// A contact listener gets notified when bodies (are about to) collide, and when they separate again.
		physicsSystem.SetContactListener(&contact_listener);


		// Optional step: Before starting the physics simulation you can optimize the broad phase. This improves collision detection performance
		// You should definitely not call this every frame or when e.g. streaming in a new level section as it is an expensive operation.
		// Instead insert all new objects in batches instead of 1 at a time to keep the broad phase efficient.
		physicsSystem.OptimizeBroadPhase();

		physicsSystem.SetGravity(JPH::Vec3(0, -20.0f, 0));

		init();

	}

	void init() {

		registerHooks();
		registerComponents();
		registerSystems();

		LogSuccess(LOG_PHYSICS, "Physics Initialized");
	}


	void registerSystems() {

		//Creation order determines the order in which these systems run within a phase
		updateSystem();
		removeStaleContactsSystem();
		syncSystem();

	}

	void registerComponents() {

		ecs.component<PhysicsSystemRef>("PhysicsSystemRef");
		ecs.emplace<PhysicsSystemRef>(physicsSystem);

	}

	//Even though we have the clear function that removes everything the on_remove hook on components are still needed
	// for when components are removed from entities such as when editing a level or during gameplay.
	void registerHooks() {

		BodyIdComponentHooks();
		joltRagdollComponentHooks();
		physicsConstraintComponentHooks();
		joltCharacterComponentHooks();
		joltRagdollFilterComponentHooks();

	}


	void BodyIdComponentHooks() {

		ecs.component<JPH::BodyID>()
			.on_remove([this](flecs::entity e, JPH::BodyID& id) {

			if (id.IsInvalid())
				return;

			//Physics Bodies don't keep track which constraints operate on them but constraints keep track of their attached bodies through pointers instead of body IDs.
			// This means that if you delete a body but not the attached constraints then you have a dangling pointer and it will crash. https://github.com/jrouwe/JoltPhysics/discussions/519#discussioncomment-5791635
			if (e.has<PhysicsConstraint>())
				e.remove<PhysicsConstraint>();

			if (bodyInterface.IsAdded(id))
				bodyInterface.RemoveBody(id);
			bodyInterface.DestroyBody(id);
			
		});
	}


	void joltRagdollComponentHooks() {

		ecs.component<JoltRagdoll>()
			.on_remove([this](flecs::entity e, JoltRagdoll& ragdoll) {

			//See the comment about Physics Bodies
			//This is needed here because if a constraint is removed from one of ragdolls bodies it will not hit the on_remove hook for bodyID. 
			if (e.has<PhysicsConstraint>())
				e.remove<PhysicsConstraint>();

			if (!ragdoll.ragdollPtr)
				return;

			ragdoll.ragdollPtr->RemoveFromPhysicsSystem();

			delete ragdoll.ragdollPtr;
			ragdoll.ragdollPtr = nullptr;

		});
	}

	void physicsConstraintComponentHooks() {

		ecs.component<PhysicsConstraint>()
			.on_remove([this](flecs::entity e, PhysicsConstraint& physicsConstraint) {

			if (!physicsConstraint.constraint)
				return;

			physicsSystem.RemoveConstraint(physicsConstraint.constraint);

			physicsConstraint.constraint = nullptr;
		});
	}


	//TODO fix the body leaking here.
	void joltCharacterComponentHooks() {

		ecs.component<JoltCharacter>()
			.on_remove([this](flecs::entity e, JoltCharacter& joltCharacter) {

			if (!joltCharacter.characterPtr)
				return;

			// See the comment about Physics Bodies
			//This is needed here because if a constraint is removed from characterController body it will not hit the on_remove hook for bodyID.
			if (e.has<PhysicsConstraint>())
				e.remove<PhysicsConstraint>();

			joltCharacter.characterPtr->RemoveFromPhysicsSystem();

			joltCharacter.characterPtr = nullptr;
		});
	}

	void joltRagdollFilterComponentHooks() {

		ecs.component<JoltRagdollFilter>()
			.on_remove([this](flecs::entity e, JoltRagdollFilter& joltRagdollFilter) {

			if (!joltRagdollFilter.filter)
				return;

			joltRagdollFilter.filter->Clear();

			delete joltRagdollFilter.filter;

			joltRagdollFilter.filter = nullptr;
		});
	}

	
	void updateSystem() {

		updateSys = ecs.system("PhysicsUpdateSys")
			.kind<PhysicsPhase>()
			.immediate()
			.run([&](flecs::iter& it) {

			frameAlternator = !frameAlternator;

			physicsSystem.Update(timeStep, cCollisionSteps, temp_allocator, job_system);

			drainContactsQueue();

		});

	}

	void drainContactsQueue() {

		while (!contact_listener.contactQueue.empty()) {

			const ContactData& contactData = contact_listener.contactQueue.front();

			//Using get_mut without a try_get here because we already checked in contact Listener
			std::vector<ContactData> & contacts = contactData.selfEntity.get_mut<ContactDataList>().contacts;

			bool updatedContact = false;
			for (ContactData& currentContact : contacts) {

				//Checking against bodyID because one Entity can have multiple physics bodies such as ragdolls.

				// TODO: The contact queue consumer matches contacts only by (selfBodyID, otherBodyID), so if one body pair
				// produces several manifolds in the same step, only the last one is kept. This happens when the other body
				// is a MeshShape, HeightFieldShape or compound shape and the touched sub-shapes have different normals, so
				// Jolt's manifold reduction doesn't merge them (e.g. a foot on a stair edge, ridge, or floor-to-ramp seam in
				// a single mesh). Flat floors, convex shapes and separate bodies are unaffected. On uneven terrain this
				// shrinks the base of support. Fix: store mSubShapeID1/mSubShapeID2 in ContactData (swapped for the e2 side),
				// include them in the match, and check that stale-contact cleanup.
				if (currentContact.otherBodyID == contactData.otherBodyID && currentContact.selfBodyID == contactData.selfBodyID) {

					currentContact = contactData;
					updatedContact = true;
					break;
					
				}
			}

			//If its a new contact then add it to the list
			if (!updatedContact) {
				contacts.emplace_back( contactData );
			}

			contact_listener.contactQueue.pop();
		}
	}

	
	void removeStaleContactsSystem() {

		removeStaleContactsSys = ecs.system<ContactDataList>("RemoveStaleContactsSys")
			.kind<PhysicsPhase>()
			.each([&](flecs::entity ent , ContactDataList & contactDataList) {

			std::vector<ContactData>& contacts = contactDataList.contacts;

			for (size_t i = 0; i < contacts.size(); i++) {

				//If frameStamp is different then its stale and remove it
				if (contacts[i].frameStamp != frameAlternator) {

					//Here we can check if the body just went to sleep somehow
					// which would allow us to set it tp ContactPhase::Sleeping and keep track of it
					//We can then add another check to skip removing sleeping Contact
					//But for now we have no need of sleeping contacts

					contacts.erase(contacts.begin() + i);
					i--; // needed because After erase, the next item shifts into i and then i++ would skip it.
				}
			}
		});

	}
	
	void syncSystem() {

		syncSys = ecs.system<Transform, JPH::BodyID, DynamicEnt>("PhysicsSyncSys")
			.kind<PhysicsPhase>()
			.each([&](flecs::entity e, Transform& transform, JPH::BodyID& physicsBody, DynamicEnt) {

			JPH::Vec3 pos;
			JPH::Quat rotation;
			bodyInterface.GetPositionAndRotation(physicsBody, pos, rotation);

			//transform.position = *reinterpret_cast<glm::vec3*>(&pos);
			transform.position = glm::vec3(pos.GetX(), pos.GetY(), pos.GetZ());

			//transform.rotation = *reinterpret_cast<glm::quat*>(&rotation);
			transform.rotation = glm::quat(rotation.GetW(), rotation.GetX(), rotation.GetY(), rotation.GetZ());

		});
	}


	
	//Clears all physics objects from the simulation.
	//taken from https://github.com/jrouwe/JoltPhysics/discussions/2150#discussioncomment-18784865
	void clear() {

		// Constraints first, since they point at bodies
		Array<Ref<Constraint>> constraints = physicsSystem.GetConstraints();
		for (Constraint* c : constraints)
			physicsSystem.RemoveConstraint(c);
		constraints.clear(); // drops the last refs so they're freed (unless you hold your own)

		// GetBodies returns every body, including ones that were created but never added
		Array<BodyID> ids, added;
		physicsSystem.GetBodies(ids);
		for (const BodyID& id : ids)
			if (bodyInterface.IsAdded(id))
				added.push_back(id);
		if (!added.empty())
			bodyInterface.RemoveBodies(added.data(), (int)added.size());
		if (!ids.empty())
			bodyInterface.DestroyBodies(ids.data(), (int)ids.size());
	}



	~Physics() {

		// Unregisters all types with the factory and cleans up the default material
		JPH::UnregisterTypes();

		// Destroy the factory
		delete JPH::Factory::sInstance;
		JPH::Factory::sInstance = nullptr;
	}
};

