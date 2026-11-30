#pragma once

#include <map>
#include <string>

#include "graphics/camera.h"
#include "graphics/light.h"
#include "graphics/material.h"
#include "sceneGraph.h"

struct SceneFileData
{
	std::string modelPath;
	Camera camera;
	LightEnvironment lights;
	// Editor-changed materials, keyed by index into the graph's nodes
	std::map<uint32_t, MaterialParams> nodeMaterials;
};

// The scene graph is passed separately because SceneGraph is move-only and
// owns a flecs world. load_scene_file clears `graph` before filling it.
bool save_scene_file(const std::string& path, const SceneFileData& data,
					 const SceneGraph& graph);
bool load_scene_file(const std::string& path, SceneFileData& data,
					 SceneGraph& graph);
