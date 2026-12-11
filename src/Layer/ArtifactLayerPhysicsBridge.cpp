module;
#include <cstdint>
#include <QVector3D>

module Artifact.Layer.PhysicsBridge;

import Physics.System;
import Physics.Mpm2D;
import Core.Simulation.Pyro;
import Artifact.Layer.Physics;

namespace Artifact::LayerPhysicsBridge {

using namespace ArtifactCore;

namespace {
Physics3DBodyMotionType toCoreMotionType(const Physics3DBodyMode mode) {
  switch (mode) {
  case Physics3DBodyMode::Static:
    return Physics3DBodyMotionType::Static;
  case Physics3DBodyMode::Kinematic:
    return Physics3DBodyMotionType::Kinematic;
  case Physics3DBodyMode::Dynamic:
  default:
    return Physics3DBodyMotionType::Dynamic;
  }
}
} // namespace

SharedPtr<Physics2D> rigidWorld(const LayerID& layerId) {
  return PhysicsSystem::instance().getRigidWorld(layerId);
}

SharedPtr<Physics2D> ensureRigidWorld(const LayerID& layerId) {
  auto world = rigidWorld(layerId);
  return world ? world : PhysicsSystem::instance().createRigidWorld(layerId);
}

void removeRigidWorld(const LayerID& layerId) {
  PhysicsSystem::instance().unregisterRigidWorld(layerId);
}

SharedPtr<Physics2D> compositionRigidWorld(const CompositionID& compositionId) {
  return PhysicsSystem::instance().getCompositionRigidWorld(compositionId);
}

SharedPtr<Physics2D> ensureCompositionRigidWorld(
    const CompositionID& compositionId) {
  auto world = compositionRigidWorld(compositionId);
  return world ? world
               : PhysicsSystem::instance().createCompositionRigidWorld(
                     compositionId);
}

bool compositionHasRigidBody3D(const CompositionID& compositionId,
                               const LayerID& layerId) {
  return PhysicsSystem::instance().compositionHasRigidBody3D(compositionId,
                                                             layerId);
}

bool addCompositionRigidBody3DBox(
    const CompositionID& compositionId, const LayerID& layerId,
    const QVector3D& positionMeters, const QVector3D& halfExtentsMeters,
    const QVector3D& rotationDegrees, float density, float friction,
    float restitution, float linearDamping, float angularDamping,
    float gravityFactor, bool continuousCollisionDetection,
    Physics3DBodyMode motionType, std::uint8_t collisionLayer,
    std::uint16_t collisionMask, bool sensor) {
  return PhysicsSystem::instance().addCompositionRigidBody3DBox(
      compositionId, layerId, positionMeters, halfExtentsMeters,
      rotationDegrees, density, friction, restitution,
      continuousCollisionDetection, toCoreMotionType(motionType),
      linearDamping, angularDamping, gravityFactor, collisionLayer,
      collisionMask, sensor);
}

bool addCompositionRigidBody3DSphere(
    const CompositionID& compositionId, const LayerID& layerId,
    const QVector3D& positionMeters, float radiusMeters,
    const QVector3D& rotationDegrees, float density, float friction,
    float restitution, float linearDamping, float angularDamping,
    float gravityFactor, bool continuousCollisionDetection,
    Physics3DBodyMode motionType, std::uint8_t collisionLayer,
    std::uint16_t collisionMask, bool sensor) {
  return PhysicsSystem::instance().addCompositionRigidBody3DSphere(
      compositionId, layerId, positionMeters, radiusMeters, rotationDegrees,
      density, friction, restitution, continuousCollisionDetection,
      toCoreMotionType(motionType), linearDamping, angularDamping,
      gravityFactor, collisionLayer, collisionMask, sensor);
}

bool setCompositionRigidBody3DMaterial(
    const CompositionID& compositionId, const LayerID& layerId,
    float friction, float restitution) {
  return PhysicsSystem::instance().setCompositionRigidBody3DMaterial(
      compositionId, layerId, friction, restitution);
}

bool setCompositionRigidBody3DDynamics(
    const CompositionID& compositionId, const LayerID& layerId,
    float density, float linearDamping, float angularDamping,
    float gravityFactor, bool continuousCollisionDetection) {
  return PhysicsSystem::instance().setCompositionRigidBody3DDynamics(
      compositionId, layerId, density, linearDamping, angularDamping,
      gravityFactor, continuousCollisionDetection);
}

bool setCompositionRigidBody3DCollision(
    const CompositionID& compositionId, const LayerID& layerId,
    std::uint8_t collisionLayer, std::uint16_t collisionMask, bool sensor) {
  return PhysicsSystem::instance().setCompositionRigidBody3DCollision(
      compositionId, layerId, collisionLayer, collisionMask, sensor);
}

void copyCompositionRigidBody3DContactSnapshot(
    const CompositionID& compositionId, Physics3DContactSnapshot& output) {
  PhysicsSystem::instance().copyCompositionRigidBody3DContactSnapshot(
      compositionId, output);
}

bool setCompositionRigidBody3DBodyTransform(
    const CompositionID& compositionId, const LayerID& layerId,
    const QVector3D& positionMeters, const QVector3D& rotationDegrees,
    float deltaSeconds) {
  return PhysicsSystem::instance().setCompositionRigidBody3DBodyTransform(
      compositionId, layerId, positionMeters, rotationDegrees, deltaSeconds);
}

void removeCompositionRigidBody3D(const CompositionID& compositionId,
                                  const LayerID& layerId) {
  PhysicsSystem::instance().removeCompositionRigidBody3D(compositionId,
                                                        layerId);
}

SharedPtr<SoftBodySolver> softBody(const LayerID& layerId) {
  return PhysicsSystem::instance().getSoftBody(layerId);
}

SharedPtr<SoftBodySolver> ensureSoftBody(const LayerID& layerId) {
  auto solver = softBody(layerId);
  return solver ? solver : PhysicsSystem::instance().createSoftBody(layerId);
}

SharedPtr<SoftBodySolver> createSoftBodyGrid(
    const LayerID& layerId, float left, float top, float width, float height,
    int columns, int rows, float pointMass, float stiffness, bool pinTopRow,
    float shearStiffness, float bendStiffness) {
  return PhysicsSystem::instance().createSoftBodyGrid(
      layerId, left, top, width, height, columns, rows, pointMass, stiffness,
      pinTopRow, shearStiffness, bendStiffness);
}

void removeSoftBody(const LayerID& layerId) {
  PhysicsSystem::instance().unregisterSoftBody(layerId);
}

void clearSoftBodyColliders(const LayerID& layerId) {
  PhysicsSystem::instance().clearSoftBodyColliders(layerId);
}

void registerSoftBodyCollider(const LayerID& layerId,
                              const SoftBodyCollider& collider) {
  PhysicsSystem::instance().registerSoftBodyCollider(layerId, collider);
}

void setSoftBodyWind(const LayerID& layerId, float x, float y,
                     float strength) {
  PhysicsSystem::instance().setSoftBodyWind(layerId, x, y, strength);
}

void configureSoftBody(const LayerID& layerId, float gravityX, float gravityY,
                       float linearDamping) {
  const auto solver = PhysicsSystem::instance().getSoftBody(layerId);
  if (!solver) return;
  solver->setGravity(gravityX, gravityY);
  solver->setLinearDamping(linearDamping);
}

SharedPtr<ClothSolver3D> cloth3D(const LayerID& layerId) {
  return PhysicsSystem::instance().getCloth3D(layerId);
}

SharedPtr<ClothSolver3D> ensureCloth3D(const LayerID& layerId) {
  auto solver = cloth3D(layerId);
  return solver ? solver : PhysicsSystem::instance().createCloth3D(layerId);
}

SharedPtr<ClothSolver3D> createCloth3DGrid(
    const LayerID& layerId, float left, float top, float width, float height,
    float depth, int columns, int rows, float pointMass, float stiffness,
    bool pinTopRow) {
  return PhysicsSystem::instance().createCloth3DGrid(
      layerId, left, top, width, height, depth, columns, rows, pointMass,
      stiffness, pinTopRow);
}

void removeCloth3D(const LayerID& layerId) {
  PhysicsSystem::instance().unregisterCloth3D(layerId);
}

void setCloth3DWind(const LayerID& layerId, float x, float y, float z,
                    float strength) {
  PhysicsSystem::instance().setCloth3DWind(layerId, x, y, z, strength);
}

SharedPtr<PyroSimulation> pyro(const LayerID& layerId) {
  return PhysicsSystem::instance().getPyroSimulation(layerId);
}

SharedPtr<PyroSimulation> ensurePyro(const LayerID& layerId) {
  auto simulation = pyro(layerId);
  return simulation ? simulation
                    : PhysicsSystem::instance().createPyroSimulation(layerId);
}

void removePyro(const LayerID& layerId) {
  PhysicsSystem::instance().unregisterPyroSimulation(layerId);
}

bool createMaterialGrid(const LayerID& layerId, float left, float top,
                        float width, float height, int columns, int rows,
                        int preset) {
  return static_cast<bool>(PhysicsSystem::instance().createMaterialGrid(
      layerId, left, top, width, height, columns, rows,
      static_cast<MpmMaterialPreset>(preset)));
}

SharedPtr<MpmSolver2D> createGranularMaterialGrid(
    std::uint64_t simulationWorldId, const LayerID& layerId, float left,
    float top, float width, float height, float domainLeft, float domainTop,
    float domainWidth, float domainHeight,
    int columns, int rows, float youngModulus, float poissonRatio,
    float frictionAngleRadians, float density, float gravityY,
    float damping, float supportRadiusLimit) {
  return PhysicsSystem::instance().createGranularMaterialGrid(
      simulationWorldId, layerId, left, top, width, height, domainLeft,
      domainTop, domainWidth, domainHeight, columns, rows, youngModulus,
      poissonRatio, frictionAngleRadians, density, gravityY, damping,
      supportRadiusLimit);
}

SharedPtr<MpmSolver2D> granularMaterialSolver(
    std::uint64_t simulationWorldId, const LayerID& layerId) {
  return PhysicsSystem::instance().getGranularMaterialSolver(
      simulationWorldId, layerId);
}

void removeGranularMaterialSolver(std::uint64_t simulationWorldId,
                                  const LayerID& layerId) {
  PhysicsSystem::instance().unregisterGranularMaterialSolver(
      simulationWorldId, layerId);
}

void setGranularMaterialGravity(std::uint64_t simulationWorldId,
                                const LayerID& layerId, float gravityX,
                                float gravityY) {
  const auto solver = PhysicsSystem::instance().getGranularMaterialSolver(
      simulationWorldId, layerId);
  if (solver) solver->setGravity(gravityX, gravityY);
}

void setGranularMaterialSolverActive(std::uint64_t simulationWorldId,
                                     const LayerID& layerId, bool active) {
  PhysicsSystem::instance().setGranularMaterialSolverActive(
      simulationWorldId, layerId, active);
}

float granularMaterialBacklogSeconds(std::uint64_t simulationWorldId,
                                     const LayerID& layerId) {
  return PhysicsSystem::instance().granularMaterialBacklogSeconds(
      simulationWorldId, layerId);
}

void removeMaterialSolver(const LayerID& layerId) {
  PhysicsSystem::instance().unregisterMaterialSolver(layerId);
}

FractureLodScale fractureLodScale() {
  const auto& settings = PhysicsSystem::instance().physicsLODSettings();
  return {settings.fractureShardScale, settings.fractureDebrisScale};
}

}
