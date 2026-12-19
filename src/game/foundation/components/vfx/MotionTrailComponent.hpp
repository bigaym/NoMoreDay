#pragma once
#include "raylib.h"
#include <vector>

namespace NoMoreDay::components {

struct MotionTrailPoint {
  Vector2 position;
  float alpha;
  float timeAlive;
  float angle;
};

struct MotionTrail {
  std::vector<MotionTrailPoint> points;
  float maxWidth = 10.0f;
  Color color = WHITE;
  float lifetime = 0.5f; // Total time a point stays alive
  float updateTimer = 0.0f;
  float minDistance = 5.0f; // Distance between points to record
  bool isActive = true;
  
  // Particle Trail Option
  bool useParticles = false;
  float emitInterval = 0.02f; // Frequent emission for smooth flow
  float emitTimer = 0.0f;
  float particleSize = 3.0f;
  Color coreColor = WHITE; // Bright center color

  // GPU Trail Path (Phase 3)
  int gpuTrailId = -1;
  bool useGPUTrail = false;
};

// JSON integration not strictly necessary for VFX-only components unless
// persisted, but good for consistency.

} // namespace NoMoreDay::components
