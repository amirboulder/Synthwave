// Active ragdoll controller using a PD controller to balance and move a ragdoll
// This system is put under gameplay code because its reusable system that can be used in multiple games.

module;

#include <cmath>
#include <algorithm> 

#include <flecs.h>

// IntelliSense only; cl.exe never sees this. Module units skip the PCH, so they
// get JPH types solely from the import, which IntelliSense reports as incomplete.
#ifdef __INTELLISENSE__
#include <Jolt/Jolt.h>
#endif

#include <magic_enum\magic_enum.hpp>


export module RagdollController;

import constants;
import Logger;
import Phases;
import Jolt;
import PhysicsComponents;
import PhysicsAnimation;
import PhysicsUtil;
import Ragdoll;
import GLM;
import Components;
import Util;


//TODO break this up into multiple systems.
void ragdollControllerSystem(flecs::world& ecs) {

	ecs.system<JoltRagdoll, JoltRagdollFilter, JoltAnimation, JPH::SkeletonPose, const RagdollLocalUps,
		HumanoidJointIndices, const ContactDataList, SupportHull, GroundContactPoints, GaitCycle, AnimationTime>("RagdollControllerSys")
		.kind<GameplayPhase>()
		.run([](flecs::iter& it) {

		JPH::PhysicsSystem& physicsSystem = it.world().get<PhysicsSystemRef>().physicsSystem;
		JPH::BodyInterface& bi = physicsSystem.GetBodyInterface();
		const JPH::BodyLockInterface& biLock = physicsSystem.GetBodyLockInterface();

		JPH::Vec3 gravity = physicsSystem.GetGravity(); //

		const ShiftWeight& shiftWeight = it.world().get<ShiftWeight>(); // This is a singleton for now

		while (it.next()) {

			flecs::field<JoltRagdoll>             joltRagdolls = it.field<JoltRagdoll>(0);
			flecs::field<JoltRagdollFilter>       joltRagdollFilters = it.field<JoltRagdollFilter>(1);
			flecs::field<JoltAnimation>           joltAnimations = it.field<JoltAnimation>(2);
			flecs::field<JPH::SkeletonPose>       skeletonPoses = it.field<JPH::SkeletonPose>(3);
			flecs::field<const RagdollLocalUps>   ragdollLocalUpsField = it.field<const RagdollLocalUps>(4);
			flecs::field<HumanoidJointIndices>    humanoidJointIndicesField = it.field<HumanoidJointIndices>(5);
			flecs::field<const ContactDataList>   contactDataLists = it.field<const ContactDataList>(6);
			flecs::field<SupportHull>             supportHulls = it.field<SupportHull>(7);
			flecs::field<GroundContactPoints>     groundContactPointsField = it.field<GroundContactPoints>(8);
			flecs::field<GaitCycle>				  gaitCycleField = it.field<GaitCycle>(9);
			flecs::field<AnimationTime>			  animationTimeField = it.field<AnimationTime>(10);

			for (size_t i : it) {
				flecs::entity ent = it.entity(i);

				JPH::Ragdoll* ragdoll = joltRagdolls[i].ragdollPtr;
				JPH::IgnoreMultipleBodiesFilter* ragdollFilter = joltRagdollFilters[i].filter;

				JPH::SkeletalAnimation* animation = joltAnimations[i].animationPtr;
				JPH::SkeletonPose& pose = skeletonPoses[i];
				const JPH::Skeleton* skeleton = pose.GetSkeleton();

				const RagdollLocalUps& localUps = ragdollLocalUpsField[i];
				HumanoidJointIndices jointIndices = humanoidJointIndicesField[i];
				const std::vector<ContactData>& contactDataList = contactDataLists[i].contacts;

				std::vector<JPH::Vec3>& supportHull = supportHulls[i].hull;
				std::vector<JPH::Vec3>& supportHullFootL = supportHulls[i].hullFootL;
				std::vector<JPH::Vec3>& supportHullFootR = supportHulls[i].hullFootR;

				std::vector<JPH::Vec3>& contactPoints = groundContactPointsField[i].points;
				std::vector<JPH::Vec3>& contactPointsFootL = groundContactPointsField[i].pointsFootL;
				std::vector<JPH::Vec3>& contactPointsFootR = groundContactPointsField[i].pointsFootR;

				GaitCycle& gaitCycle = gaitCycleField[i];

				float& animTime = animationTimeField[i].time;

				//This is temporary and should eventually be governed by animation playback speed.
				const float shiftDuration = timeStep * 30; // 0.5 secs using 1/60 as timeStep;

				animTime += timeStep;
				animation->Sample(animTime, pose);

				JPH::SkeletonPose::JointState& hipJoint = pose.GetJoint(0);

				//Place the skeletons root joint on the ragdolls first body so that we draw the pose in the right place
				JPH::RVec3 root_offset;
				ragdoll->GetRootTransform(root_offset, hipJoint.mRotation);
				hipJoint.mTranslation = JPH::Vec3::sZero(); // strip baked root translation
				pose.SetRootOffset(root_offset);

				JPH::BodyID rootID = ragdoll->GetBodyID(0);

				JPH::Vec3 rootPos = bi.GetPosition(rootID);
				JPH::Quat rootRot = bi.GetRotation(rootID);
				JPH::Vec3 rootLinearVelocity = bi.GetLinearVelocity(rootID);

				GroundInfo groundInfo = Utils::Phys::CheckGround(physicsSystem, rootPos, excludeSensors, *ragdollFilter);

				//Calculate the ragdolls inertia
				RagdollInertia ragdollInertia = ragdoll::computeRagdollInertia(ragdoll, biLock, groundInfo.groundPoint);

				JPH::BodyID	footLBodyId = ragdoll->GetBodyID(jointIndices.ankleL);
				JPH::BodyID	footRBodyId = ragdoll->GetBodyID(jointIndices.ankleR);

				JPH::BodyID	lowerLegLBodyId = ragdoll->GetBodyID(jointIndices.lowerLegL);
				JPH::BodyID	lowerLegRBodyId = ragdoll->GetBodyID(jointIndices.lowerLegR);

				JPH::Vec3 groundNormalFootL{};
				JPH::Vec3 groundNormalFootR{};

				uint16_t numGroundContactsFootL{};
				uint16_t numGroundContactsFootR{};

				JPH::Vec3 supportVelocity{};
				size_t numValidContactsCounter{ 0 };


				contactPoints.clear();
				contactPointsFootL.clear();
				contactPointsFootR.clear();
				for (const ContactData& contactData : contactDataList) {

					if (contactData.selfBodyID != footLBodyId && contactData.selfBodyID != footRBodyId)
						continue;

					if (contactData.selfEntity == contactData.otherEntity) //remove contacts between ragdoll parts
						continue;

					if (contactData.selfBodyID == footLBodyId) {

						groundNormalFootL += contactData.normal;
						numGroundContactsFootL++;
					}

					if (contactData.selfBodyID == footRBodyId) {

						groundNormalFootR += contactData.normal;
						numGroundContactsFootR++;
					}

					for (int j = 0; j < contactData.contactPointsData.numValidPoints; j++) {

						contactPoints.emplace_back(contactData.contactPointsData.points[j]);

						supportVelocity += contactData.otherLinearVelocity;
						numValidContactsCounter++;

						if (contactData.selfBodyID == footLBodyId) {

							contactPointsFootL.emplace_back(contactData.contactPointsData.points[j]);
						}
						else {

							contactPointsFootR.emplace_back(contactData.contactPointsData.points[j]);
						}
					}
				}

				if (numValidContactsCounter > 0) {
					supportVelocity /= numValidContactsCounter;
				}

				groundNormalFootL = groundNormalFootL.NormalizedOr(JPH::Vec3::sZero());
				groundNormalFootR = groundNormalFootR.NormalizedOr(JPH::Vec3::sZero());

				supportHull.clear();
				supportHullFootL.clear();
				supportHullFootR.clear();

				supportHull = Utils::Phys::buildConvexHull(contactPoints);
				supportHullFootL = Utils::Phys::buildConvexHull(contactPointsFootL);
				supportHullFootR = Utils::Phys::buildConvexHull(contactPointsFootR);

				//const flecs::world_info_t* info = ecs.get_info();
				//int64_t frame = info->frame_count_total;

				if (supportHull.size() == 0) {

					//TODO switch to a falling animation if greater than X distance from the ground.
					ragdoll->DriveToPoseUsingMotors(pose);
					continue;
				}


				std::optional<AreaAndCentroid> areaAndCentroidOpt = Utils::Phys::calculateAreaAndCentroid(supportHull);
				std::optional<AreaAndCentroid> areaAndCentroidOptFootL = Utils::Phys::calculateAreaAndCentroid(supportHullFootL);
				std::optional<AreaAndCentroid> areaAndCentroidOptFootR = Utils::Phys::calculateAreaAndCentroid(supportHullFootR);

				//somewhat redundant because we already checked for supportHull.size() == 0.
				if (!areaAndCentroidOpt.has_value()) {
					LogInfo(LOG_Gameplay, "somehow areaAndCentroidOpt has no value ¯\(ツ)/¯");
					continue;
				}

				float supportHullArea = areaAndCentroidOpt.value().area;
				JPH::Vec3 centroid = areaAndCentroidOpt.value().centroid;

				JPH::Vec3 balanceTarget{};
				JPH::Vec3 stanceTarget = centroid;


				switch (shiftWeight)
				{
				case ShiftWeight::NONE: // back to neutral

					//Always drives toward zero
					gaitCycle.shiftProgress -= std::copysign(std::min(timeStep / shiftDuration, std::abs(gaitCycle.shiftProgress)), gaitCycle.shiftProgress);

					break;

				case ShiftWeight::RIGHT:

					gaitCycle.shiftProgress += timeStep / shiftDuration;
					break;

				case ShiftWeight::LEFT:

					gaitCycle.shiftProgress -= timeStep / shiftDuration;
					break;
				}


				gaitCycle.shiftProgress = std::clamp(gaitCycle.shiftProgress, -1.0f, 1.0f);


				if (gaitCycle.shiftProgress == 0.0f) {

					gaitCycle.phase = GaitPhase::DoubleSupport;
				}

				if (gaitCycle.shiftProgress == 1.0f && areaAndCentroidOptFootR.has_value()) {

					stanceTarget = areaAndCentroidOptFootR.value().centroid;
					gaitCycle.phase = GaitPhase::SingleSupportR;
				}
				else if (gaitCycle.shiftProgress > 0.0f) {

					if (areaAndCentroidOptFootR.has_value()) {
						stanceTarget = areaAndCentroidOptFootR.value().centroid;
					}

					gaitCycle.phase = GaitPhase::ShiftToR;
				}

				if (gaitCycle.shiftProgress == -1.0f && areaAndCentroidOptFootL.has_value()) {

					stanceTarget = areaAndCentroidOptFootL.value().centroid;
					gaitCycle.phase = GaitPhase::SingleSupportL;
				}
				else if (gaitCycle.shiftProgress < 0.0f) {

					if (areaAndCentroidOptFootL.has_value()) {
						stanceTarget = areaAndCentroidOptFootL.value().centroid;
					}
					gaitCycle.phase = GaitPhase::ShiftToL;

				}




				// Knee bend block
				/*
				if (gaitCycle.phase == GaitPhase::SingleSupportR) {

					gaitCycle.kneeBendProgress += timeStep / shiftDuration;
					gaitCycle.kneeBendProgress = std::clamp(gaitCycle.kneeBendProgress, 0.0f, 1.0f);
				}
				else {

					gaitCycle.kneeBendProgress -= timeStep / shiftDuration;
					gaitCycle.kneeBendProgress = std::clamp(gaitCycle.kneeBendProgress, 0.0f, 1.0f);
				}
				*/




				std::vector<JPH::Vec3>* activeHull = nullptr;

				if (gaitCycle.phase == GaitPhase::DoubleSupport) {

					balanceTarget = centroid;
					activeHull = &supportHull;
				}
				if (gaitCycle.phase == GaitPhase::ShiftToL) {

					balanceTarget = centroid + std::abs(gaitCycle.shiftProgress) * (stanceTarget - centroid);
					activeHull = &supportHull;
				}
				if (gaitCycle.phase == GaitPhase::ShiftToR) {

					balanceTarget = centroid + std::abs(gaitCycle.shiftProgress) * (stanceTarget - centroid);
					activeHull = &supportHull;
				}
				if (gaitCycle.phase == GaitPhase::SingleSupportL) {

					balanceTarget = stanceTarget;
					activeHull = &supportHullFootL;
				}
				if (gaitCycle.phase == GaitPhase::SingleSupportR) {

					balanceTarget = stanceTarget;
					activeHull = &supportHullFootR;
				}




				JPH::Vec3 relativeVelocity = ragdollInertia.comVelocity - supportVelocity;
				relativeVelocity.SetY(0.0f);


				JPH::Vec3 comOffset = balanceTarget - ragdollInertia.com;
				comOffset.SetY(0.0f);

				const float bodyMass = ragdollInertia.totalMass; //TODO DON'T calculate every frame 
				const float g = gravity.Length();    //TODO DON'T calculate every frame 
				const float comHeight = std::max(ragdollInertia.com.GetY() - centroid.GetY(), 0.1f);

				const float omegaNaught = std::sqrt(g / comHeight); // natural frequency of an inverted pendulum

				float positionGain = 1.1f; // scales the velocityGain
				float velocityGain = positionGain * (1 / omegaNaught);

				// Ankle authority differs per direction (rad). Starting values
				//const float maxLeanBackward = 0.25f; // body leaning forward -> pressure moves to the toes (long lever)
				//const float maxLeanForward = 0.12f;  // body leaning back    -> pressure moves to the heel (short lever)
				//const float maxLeanSide = 0.0f;     // pressure moves to the foot's side edge (shortest lever)


				const float hipGain = 0.1f;
				const float legsGain = 1.0f;
				const float maxhipLean = 0.5f;

				float legsAngle{};

				//how much to correct described as a horizontal vector
				// The ragdoll's own horizontal axes. Sideways = left foot -> right foot, flattened.
				JPH::Vec3 footPosL = JPH::Vec3(bi.GetCenterOfMassPosition(footLBodyId));
				JPH::Vec3 footPosR = JPH::Vec3(bi.GetCenterOfMassPosition(footRBodyId));
				JPH::Vec3 sideAxis = footPosR - footPosL;
				sideAxis.SetY(0.0f);
				sideAxis = sideAxis.NormalizedOr(JPH::Vec3::sAxisX());
				JPH::Vec3 fwdAxis = JPH::Vec3::sAxisY().Cross(sideAxis);

				JPH::Vec3 XCoM = ragdollInertia.com + relativeVelocity / omegaNaught; // XCoM = extrapolated center of mass



				float stabilityMargin = -FLT_MAX;
				stabilityMargin = Utils::Phys::calculateStabilityMargin(supportHull, XCoM);
				//LogInfo(LOG_Gameplay, "stabilityMargin :  %f", stabilityMargin);

				// Uncapped PD output: the direction and amount the CoM should move
				JPH::Vec3 rawCorrection = positionGain * comOffset - velocityGain * relativeVelocity;


				const float centerOfPressureGain = 1.0f;


				JPH::Vec3 desiredPosition = XCoM + centerOfPressureGain * (XCoM - balanceTarget);
				JPH::Vec3 positionClamped = Utils::Phys::closestPointInHullXZ(*activeHull, desiredPosition);

				float scale = positionGain / centerOfPressureGain;
				JPH::Vec3 ankleCorrection = scale * (XCoM - positionClamped);
				ankleCorrection.SetY(0.0f);
				JPH::Vec3 hipCorrection = scale * (positionClamped - desiredPosition);
				hipCorrection.SetY(0.0f);


				if (numGroundContactsFootL > 0 && numGroundContactsFootR > 0) {

					float sideCorrection = (ankleCorrection + hipCorrection).Dot(sideAxis);
					ankleCorrection = ankleCorrection.Dot(fwdAxis) * fwdAxis; // FWW ankle correction only 

					legsAngle = std::clamp(legsGain * sideCorrection, -maxhipLean, maxhipLean);

				}
				else {

					legsAngle = std::clamp(hipGain * hipCorrection.Dot(sideAxis), -maxhipLean, maxhipLean);

				}

				// Share of body weight on each foot (lever rule), 0..1
				//This only works when the feet are parallel.
				float stanceWidth = (footPosR - footPosL).Dot(sideAxis);
				float loadR = 0.5f;
				if (stanceWidth > 1e-3f) {
					loadR = std::clamp((ragdollInertia.com - footPosL).Dot(sideAxis) / stanceWidth, 0.0f, 1.0f);
				}
				float loadL = 1.0f - loadR;

				// Full authority while a foot carries at least half the weight, fading to zero as it unloads
				float ankleWeightL = std::min(2.0f * loadL, 1.0f);
				float ankleWeightR = std::min(2.0f * loadR, 1.0f);

				//Turn the correction vector into a hinge
				JPH::Vec3 axisWorld = JPH::Vec3::sAxisY().Cross(ankleCorrection).NormalizedOr(JPH::Vec3::sZero());

				JPH::Vec3 hipAxisWorld = JPH::Vec3::sAxisY().Cross(fwdAxis).NormalizedOr(JPH::Vec3::sZero());

				float ankleAngle = ankleCorrection.Length();
				float hipAngle = hipCorrection.Dot(fwdAxis);



				if (numGroundContactsFootL > 0) {

					JPH::Quat footLActualRotation = bi.GetRotation(footLBodyId);
					JPH::Quat LowerLegLActualRotation = bi.GetRotation(lowerLegLBodyId);
					JPH::Vec3 footLWorldUp = footLActualRotation * localUps.footL;
					JPH::Quat footLDesired = JPH::Quat::sFromTo(footLWorldUp, -groundNormalFootL) * footLActualRotation;

					JPH::SkeletonPose::JointState& ankleJointL = pose.GetJoint(jointIndices.ankleL);

					JPH::Vec3 lowerLegLWorldUp = bi.GetRotation(lowerLegLBodyId) * localUps.lowerLegL;

					JPH::Vec3 shinLTargetUp = (lowerLegLWorldUp - lowerLegLWorldUp.Dot(fwdAxis) * fwdAxis).NormalizedOr(lowerLegLWorldUp);
					JPH::Quat shinLNoFwdTilt = JPH::Quat::sFromTo(lowerLegLWorldUp, shinLTargetUp) * LowerLegLActualRotation;

					JPH::Quat desiredShinL = shinLNoFwdTilt;

					if (ankleAngle > 1e-4f)
					{
						desiredShinL = JPH::Quat::sRotation(axisWorld, ankleAngle * ankleWeightL) * shinLNoFwdTilt;
					}

					ankleJointL.mRotation = desiredShinL.Conjugated() * footLDesired;
				}



				if (numGroundContactsFootR > 0) {

					JPH::SkeletonPose::JointState& ankleJointR = pose.GetJoint(jointIndices.ankleR);
					JPH::Quat footRActualRotation = bi.GetRotation(footRBodyId);
					JPH::Quat LowerLegRActualRotation = bi.GetRotation(lowerLegRBodyId);
					JPH::Vec3 footRWorldUp = footRActualRotation * localUps.footR;

					JPH::Vec3 lowerLegRWorldUp = bi.GetRotation(lowerLegRBodyId) * localUps.lowerLegR;

					JPH::Quat footRDesired = JPH::Quat::sFromTo(footRWorldUp, -groundNormalFootR) * footRActualRotation;

					JPH::Vec3 shinRTargetUp = (lowerLegRWorldUp - lowerLegRWorldUp.Dot(fwdAxis) * fwdAxis).NormalizedOr(lowerLegRWorldUp);
					JPH::Quat shinRNoFwdTilt = JPH::Quat::sFromTo(lowerLegRWorldUp, shinRTargetUp) * LowerLegRActualRotation;

					JPH::Quat desiredShinR = shinRNoFwdTilt;

					if (ankleAngle > 1e-4f)
					{
						desiredShinR = JPH::Quat::sRotation(axisWorld, ankleAngle * ankleWeightR) * shinRNoFwdTilt;
					}

					ankleJointR.mRotation = desiredShinR.Conjugated() * footRDesired;
				}

				//when we stand on one leg we often push off with that leg to push the center of balance towards the other foot.


				if (gaitCycle.kneeBendProgress > 0.0f) {

					JPH::SkeletonPose::JointState& lowerlegL = pose.GetJoint(jointIndices.lowerLegL);
					float rotationAngle = 1.57f * gaitCycle.kneeBendProgress;
					lowerlegL.mRotation = JPH::Quat::sRotation(JPH::Vec3::sAxisX(), rotationAngle);

				}



				JPH::Vec3 axisHipsLocal = (rootRot.Conjugated() * fwdAxis).Normalized();

				//JPH::SkeletonPose::JointState& hips = pose.GetJoint(jointIndices.hips);
				JPH::SkeletonPose::JointState& upperLegL = pose.GetJoint(jointIndices.upperLegL);
				JPH::SkeletonPose::JointState& upperLegR = pose.GetJoint(jointIndices.upperLegR);

				upperLegL.mRotation = JPH::Quat::sRotation(axisHipsLocal, legsAngle) * upperLegL.mRotation;
				upperLegR.mRotation = JPH::Quat::sRotation(axisHipsLocal, legsAngle) * upperLegR.mRotation;


				////////////////////////////////////////////////////////
				////////////////////////////////////////////////////////

				JPH::Vec3 footRUpLog = bi.GetRotation(footRBodyId) * localUps.footR;
				float footRollR = std::atan2(footRUpLog.Dot(sideAxis), footRUpLog.GetY()); // rad, foot on its side edge
				float footPitchR = std::atan2(footRUpLog.Dot(fwdAxis), footRUpLog.GetY()); // rad, toe/heel up

				JPH::Vec3 footLUpLog = bi.GetRotation(footLBodyId) * localUps.footL;
				float footRollL = std::atan2(footLUpLog.Dot(sideAxis), footLUpLog.GetY()); // rad, + = inner edge for the left foot

				JPH::Vec3 shinLUpLog = bi.GetRotation(lowerLegLBodyId) * localUps.lowerLegL;
				JPH::Vec3 shinRUpLog = bi.GetRotation(lowerLegRBodyId) * localUps.lowerLegR;
				float shinPitchL = std::atan2(shinLUpLog.Dot(fwdAxis), shinLUpLog.GetY()); // rad, + = shin leans forward
				float shinPitchR = std::atan2(shinRUpLog.Dot(fwdAxis), shinRUpLog.GetY());
				float ankF = -ankleAngle * axisWorld.Dot(sideAxis);                        // commanded shin lean, + = forward

				LogInfo(LOG_Gameplay,
					"%s sp=%.2f loadR=%.2f wL=%.2f wR=%.2f | mAll=%.3f tgtF=%.3f desF=%.3f clF=%.3f hipF=%.3f velF=%.3f | "
					"cmdL=%.3f shinL=%.3f cmdR=%.3f shinR=%.3f | tgtS=%.3f legs=%.3f | rollL=%.3f rollR=%.3f | xcom=(%.3f, %.3f)",
					magic_enum::enum_name(gaitCycle.phase).data(), gaitCycle.shiftProgress, loadR, ankleWeightL, ankleWeightR,
					stabilityMargin, (balanceTarget - XCoM).Dot(fwdAxis),
					(desiredPosition - XCoM).Dot(fwdAxis), (positionClamped - XCoM).Dot(fwdAxis),
					hipAngle, relativeVelocity.Dot(fwdAxis),
					ankF * ankleWeightL, shinPitchL, ankF * ankleWeightR, shinPitchR,
					(balanceTarget - XCoM).Dot(sideAxis), legsAngle,
					footRollL, footRollR,
					XCoM.GetX(), XCoM.GetZ());



				if (!ragdoll->IsActive()) {
					//LogInfo(LOG_Gameplay, "Ragdoll is sleeping!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!");
					ragdoll->Activate();
				}

				//////////////////////

				// Adjusts motor stiffness to improve stability
				const float tippingStiffness = bodyMass * g * comHeight;      // N*m/rad gravity "pulls" with per rad of lean
				const float ankleStiffness = 2.0f * tippingStiffness;       // per ankle -> 4x the threshold in total
				const float ankleDamping = 2.0f * bodyMass * comHeight * std::sqrt(g * comHeight); // per ankle, ~critical
				const float ankleTorqueLimit = 10.0f * tippingStiffness;      // N*m

				const JPH::RagdollSettings* ragdollSettings = ragdoll->GetRagdollSettings();
				std::vector<int> anklesJointIndices{ jointIndices.ankleL, jointIndices.ankleR };


				for (size_t j = 0; j < anklesJointIndices.size(); j++) {

					JPH::SwingTwistConstraint* ankle =
						static_cast<JPH::SwingTwistConstraint*>(ragdoll->GetConstraint(ragdollSettings->GetConstraintIndexForBodyIndex(anklesJointIndices[j])));

					JPH::MotorSettings* motors[] = { &ankle->GetSwingMotorSettings(), &ankle->GetTwistMotorSettings() };

					for (JPH::MotorSettings* motor : motors)
					{
						motor->mSpringSettings.mMode = JPH::ESpringMode::StiffnessAndDamping;
						motor->mSpringSettings.mStiffness = ankleStiffness;
						motor->mSpringSettings.mDamping = ankleDamping;
						motor->SetTorqueLimit(ankleTorqueLimit);
					}
				}


				//////////////////////////



				ragdoll->DriveToPoseUsingMotors(pose);

#ifdef JPH_DEBUG_RENDERER

				pose.CalculateJointMatrices();
				pose.Draw({}, JPH::DebugRenderer::sInstance);

				JPH::DebugRenderer* dr = JPH::DebugRenderer::sInstance;
				const JPH::Vec3 lift(0.0f, 0.03f, 0.0f); // keeps lines from z-fighting with the ground
				// Raw contact points (small)
				for (const JPH::Vec3& p : contactPoints)
					dr->DrawMarker(p + lift, JPH::Color::sGrey, 0.03f);
				// Hull edges: green while CoM is inside, red once it's outside
				JPH::Color hullColor = stabilityMargin > 0.0f ? JPH::Color::sGreen : JPH::Color::sRed;
				for (size_t j = 0; j < supportHull.size(); j++) {
					const JPH::Vec3& a = supportHull[j];
					const JPH::Vec3& b = supportHull[(j + 1) % supportHull.size()];
					dr->DrawLine(a + lift, b + lift, hullColor);
				}

				// Centroid, and the CoM projected straight down to the same height
				JPH::Vec3 comGround = ragdollInertia.com;
				comGround.SetY(centroid.GetY());

				dr->DrawMarker(balanceTarget + lift, JPH::Color::sYellow, 0.1f); // WHERE we want to push the COM to
				dr->DrawMarker(comGround + lift, JPH::Color::sCyan, 0.1f); // WHERE it currently is
				dr->DrawArrow(comGround + lift, comGround + lift + ankleCorrection, JPH::Color::sOrange, 0.05f); // Where the controller is pushing

#endif


			}
		}
	});
}



export struct RagdollController {

public:

	RagdollController(flecs::world& ecs) {

		ecs.module<RagdollController>();

		//All the ragdoll systems go here.
		ragdollControllerSystem(ecs);

		LogSuccess(LOG_Gameplay, "RagdollController Initialized");
	}

};

