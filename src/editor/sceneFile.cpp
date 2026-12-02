#include "sceneFile.h"

#include <fstream>
#include <glm/gtc/type_ptr.hpp>
#include <nlohmann/json.hpp>

#include "logger.h"

using json = nlohmann::json;

// =============================================================================
// Helpers
// =============================================================================

static json vec3_to_json(const glm::vec3& v)
{
	return json::array({v.x, v.y, v.z});
}

static glm::vec3 json_to_vec3(const json& j)
{
	return {j[0].get<float>(), j[1].get<float>(), j[2].get<float>()};
}

static json mat4_to_json(const glm::mat4& m)
{
	json arr = json::array();
	const float* p = glm::value_ptr(m);
	for (int i = 0; i < 16; ++i) arr.push_back(p[i]);
	return arr;
}

static glm::mat4 json_to_mat4(const json& j)
{
	glm::mat4 m;
	float* p = glm::value_ptr(m);
	for (int i = 0; i < 16; ++i) p[i] = j[i].get<float>();
	return m;
}

static json light_to_json(const LightComponent& l)
{
	return {
		{"type", light_type_name(l.type)},
		{"color", vec3_to_json(l.color)},
		{"intensity", l.intensity},
		{"radius", l.radius},
		{"innerConeAngle", l.innerConeAngle},
		{"outerConeAngle", l.outerConeAngle},
	};
}

static bool json_to_light(const json& j, LightComponent& out)
{
	std::string type = j.value("type", std::string{});
	if (type == "Directional")
		out.type = LightType::Directional;
	else if (type == "Point")
		out.type = LightType::Point;
	else if (type == "Spot")
		out.type = LightType::Spot;
	else
		return false;

	if (j.contains("color")) out.color = json_to_vec3(j["color"]);
	out.intensity = j.value("intensity", 1.0f);
	out.radius = j.value("radius", 10.0f);
	out.innerConeAngle = j.value("innerConeAngle", glm::radians(25.0f));
	out.outerConeAngle = j.value("outerConeAngle", glm::radians(35.0f));
	return true;
}

static const char* alpha_mode_name(AlphaMode mode)
{
	switch (mode)
	{
		case AlphaMode::Mask:
			return "Mask";
		case AlphaMode::Blend:
			return "Blend";
		default:
			return "Opaque";
	}
}

// In TextureSlot order
static const char* const TEXTURE_KEYS[TEXTURE_SLOT_COUNT] = {
	"baseColor", "metallicRoughness", "normal", "occlusion", "emissive"};

static json material_to_json(const MaterialParams& m)
{
	const glm::vec4& c = m.baseColorFactor;
	json j = {
		{"baseColor", json::array({c.r, c.g, c.b, c.a})},
		{"metallic", m.metallicFactor},
		{"roughness", m.roughnessFactor},
		{"emissive", vec3_to_json(m.emissiveFactor)},
		{"normalScale", m.normalScale},
		{"occlusionStrength", m.occlusionStrength},
		{"alphaMode", alpha_mode_name(m.alphaMode)},
		{"alphaCutoff", m.alphaCutoff},
	};
	json textures = json::object();
	for (size_t i = 0; i < TEXTURE_SLOT_COUNT; ++i)
		if (m.textureOverrides[i].has_value())
			textures[TEXTURE_KEYS[i]] = *m.textureOverrides[i];
	if (!textures.empty()) j["textures"] = textures;
	return j;
}

static bool is_network_path(const std::string& path)
{
	auto is_slash = [](char c) { return c == '/' || c == '\\'; };
	return path.size() >= 2 && is_slash(path[0]) && is_slash(path[1]);
}

// Returns false on malformed input. Values go straight to the GPU, so they are
// clamped to the ranges the editor allows.
static bool json_to_material(const json& j, MaterialParams& out)
{
	try
	{
		const json& base = j.at("baseColor");
		const json& emissive = j.at("emissive");
		if (!base.is_array() || base.size() != 4 || !emissive.is_array() ||
			emissive.size() != 3)
			return false;

		for (int i = 0; i < 4; ++i)
			out.baseColorFactor[i] =
				glm::clamp(base[i].get<float>(), 0.0f, 1.0f);
		out.emissiveFactor = glm::max(json_to_vec3(emissive), glm::vec3(0.0f));
		out.metallicFactor =
			glm::clamp(j.at("metallic").get<float>(), 0.0f, 1.0f);
		out.roughnessFactor =
			glm::clamp(j.at("roughness").get<float>(), 0.0f, 1.0f);
		out.normalScale = glm::max(j.at("normalScale").get<float>(), 0.0f);
		out.occlusionStrength =
			glm::clamp(j.at("occlusionStrength").get<float>(), 0.0f, 1.0f);
		out.alphaCutoff =
			glm::clamp(j.at("alphaCutoff").get<float>(), 0.0f, 1.0f);

		std::string mode = j.at("alphaMode").get<std::string>();
		if (mode == "Mask")
			out.alphaMode = AlphaMode::Mask;
		else if (mode == "Blend")
			out.alphaMode = AlphaMode::Blend;
		else if (mode == "Opaque")
			out.alphaMode = AlphaMode::Opaque;
		else
			return false;

		if (j.contains("textures"))
		{
			const json& textures = j["textures"];
			for (size_t i = 0; i < TEXTURE_SLOT_COUNT; ++i)
			{
				if (!textures.contains(TEXTURE_KEYS[i])) continue;
				std::string path =
					textures.at(TEXTURE_KEYS[i]).get<std::string>();
				// Scene files get shared, and opening a UNC path would make
				// Windows contact a server chosen by the file.
				if (is_network_path(path))
					LOG_WARN("load_scene_file: ignoring network texture '%s'",
							 path.c_str());
				else
					out.textureOverrides[i] = path;
			}
		}
		return true;
	}
	catch (const json::exception&)
	{
		return false;
	}
}

// =============================================================================
// Save
// =============================================================================

bool save_scene_file(const std::string& path, const SceneFileData& data,
					 const SceneGraph& graph)
{
	LOG_INFO("save_scene_file: writing %zu nodes to '%s'", graph.nodes.size(),
			 path.c_str());
	json root;
	root["version"] = 2;
	root["modelPath"] = data.modelPath;

	// Camera
	root["camera"] = {
		{"position", vec3_to_json(data.camera.position)},
		{"yaw", data.camera.yaw},
		{"pitch", data.camera.pitch},
		{"fov", data.camera.fov},
	};

	// Lights
	json lightsObj;
	lightsObj["ambient"] = {
		{"color", vec3_to_json(data.lights.ambient.color)},
		{"intensity", data.lights.ambient.intensity},
	};

	// Directional/point/spot lights are saved on their scene nodes.
	root["lights"] = lightsObj;

	// Scene graph nodes
	json nodesArr = json::array();
	for (const auto& node : graph.nodes)
	{
		json n;
		n["name"] = node.name;
		n["localTransform"] = mat4_to_json(node.transform().local);
		n["meshIndex"] = node.mesh_index().has_value()
							 ? json(node.mesh_index().value())
							 : json(nullptr);
		n["modelPath"] = node.entity.has<MeshRef>()
							 ? node.entity.try_get<MeshRef>()->modelPath
							 : std::string{};
		n["meshIndexInModel"] =
			node.entity.has<MeshRef>()
				? node.entity.try_get<MeshRef>()->meshIndexInModel
				: 0u;
		auto editedMaterial =
			data.nodeMaterials.find(static_cast<uint32_t>(nodesArr.size()));
		if (editedMaterial != data.nodeMaterials.end())
			n["material"] = material_to_json(editedMaterial->second);
		n["parent"] =
			node.parent.has_value() ? json(node.parent.value()) : json(nullptr);
		if (const auto* light = node.entity.try_get<LightComponent>())
			n["light"] = light_to_json(*light);
		if (const auto* splat = node.entity.try_get<SplatComponent>())
		{
			n["splat"] = {
				{"path", splat->path},
				{"mode", splat->mode == SplatRenderMode::Points ? "Points"
																: "Gaussian"},
				{"pointSize", splat->pointSize},
			};
		}

		json children = json::array();
		for (uint32_t c : node.children) children.push_back(c);
		n["children"] = children;

		nodesArr.push_back(n);
	}
	root["nodes"] = nodesArr;

	std::ofstream f(path);
	if (!f)
	{
		LOG_ERROR("save_scene_file: cannot open '%s' for writing",
				  path.c_str());
		return false;
	}
	f << root.dump(2);
	return f.good();
}

// =============================================================================
// Load
// =============================================================================

bool load_scene_file(const std::string& path, SceneFileData& data,
					 SceneGraph& graph)
{
	std::ifstream f(path);
	if (!f)
	{
		LOG_ERROR("load_scene_file: cannot open '%s'", path.c_str());
		return false;
	}

	json root;
	try
	{
		root = json::parse(f);
	}
	catch (const std::exception& e)
	{
		LOG_ERROR("load_scene_file: JSON parse error in '%s': %s", path.c_str(),
				  e.what());
		return false;
	}

	data.modelPath = root.value("modelPath", std::string{});

	// Camera
	if (root.contains("camera"))
	{
		const auto& cam = root["camera"];
		if (cam.contains("position"))
			data.camera.position = json_to_vec3(cam["position"]);
		data.camera.yaw = cam.value("yaw", -90.0f);
		data.camera.pitch = cam.value("pitch", 0.0f);
		data.camera.fov = cam.value("fov", 45.0f);

		// Reconstruct front vector from yaw/pitch
		glm::vec3 d;
		d.x = std::cos(glm::radians(data.camera.yaw)) *
			  std::cos(glm::radians(data.camera.pitch));
		d.y = std::sin(glm::radians(data.camera.pitch));
		d.z = std::sin(glm::radians(data.camera.yaw)) *
			  std::cos(glm::radians(data.camera.pitch));
		data.camera.front = glm::normalize(d);
	}

	// Lights
	if (root.contains("lights"))
	{
		const auto& lts = root["lights"];
		if (lts.contains("ambient"))
		{
			const auto& amb = lts["ambient"];
			if (amb.contains("color"))
				data.lights.ambient.color = json_to_vec3(amb["color"]);
			data.lights.ambient.intensity = amb.value("intensity", 0.03f);
		}

		// Version 1 kept typed light arrays here. They are converted to light
		// nodes once the node list has been read.
		data.lights.directionals.clear();
		if (lts.contains("directionals"))
		{
			for (const auto& d : lts["directionals"])
			{
				DirectionalLight dl;
				if (d.contains("direction"))
					dl.direction = json_to_vec3(d["direction"]);
				if (d.contains("color")) dl.color = json_to_vec3(d["color"]);
				dl.intensity = d.value("intensity", 1.0f);
				data.lights.directionals.push_back(dl);
			}
		}

		data.lights.points.clear();
		if (lts.contains("points"))
		{
			for (const auto& p : lts["points"])
			{
				PointLight pl;
				if (p.contains("position"))
					pl.position = json_to_vec3(p["position"]);
				if (p.contains("color")) pl.color = json_to_vec3(p["color"]);
				pl.intensity = p.value("intensity", 1.0f);
				pl.radius = p.value("radius", 10.0f);
				data.lights.points.push_back(pl);
			}
		}

		data.lights.spots.clear();
		if (lts.contains("spots"))
		{
			for (const auto& s : lts["spots"])
			{
				SpotLight sl;
				if (s.contains("position"))
					sl.position = json_to_vec3(s["position"]);
				if (s.contains("direction"))
					sl.direction = json_to_vec3(s["direction"]);
				if (s.contains("color")) sl.color = json_to_vec3(s["color"]);
				sl.intensity = s.value("intensity", 1.0f);
				sl.radius = s.value("radius", 10.0f);
				sl.innerConeAngle =
					s.value("innerConeAngle", glm::radians(25.0f));
				sl.outerConeAngle =
					s.value("outerConeAngle", glm::radians(35.0f));
				data.lights.spots.push_back(sl);
			}
		}
	}

	// Scene graph nodes
	graph.clear();
	if (root.contains("nodes"))
	{
		std::vector<std::optional<uint32_t>> requestedParents;
		for (const auto& n : root["nodes"])
		{
			uint32_t nodeIdx = static_cast<uint32_t>(graph.nodes.size());
			SceneNode& node = graph.push_node();
			node.name = n.value("name", std::string{});
			if (n.contains("localTransform"))
				node.transform().local = json_to_mat4(n["localTransform"]);
			node.transform().world = node.transform().local;

			MeshRef mesh;
			if (n.contains("meshIndex") && !n["meshIndex"].is_null())
				mesh.meshIndex = n["meshIndex"].get<uint32_t>();
			mesh.modelPath = n.value("modelPath", std::string{});
			mesh.meshIndexInModel = n.value("meshIndexInModel", 0u);
			if (mesh.meshIndex || !mesh.modelPath.empty())
				node.entity.set<MeshRef>(mesh);

			if (n.contains("material"))
			{
				MaterialParams params;
				if (json_to_material(n["material"], params))
					data.nodeMaterials[nodeIdx] = params;
				else
					LOG_WARN("load_scene_file: node '%s' has a bad material",
							 node.name.c_str());
			}

			requestedParents.push_back(
				n.contains("parent") && !n["parent"].is_null()
					? std::optional<uint32_t>{n["parent"].get<uint32_t>()}
					: std::nullopt);

			if (n.contains("splat"))
			{
				const auto& sj = n["splat"];
				SplatComponent splat;
				splat.path = sj.value("path", std::string{});
				splat.mode = sj.value("mode", std::string{}) == "Points"
								 ? SplatRenderMode::Points
								 : SplatRenderMode::Gaussian;
				splat.pointSize = sj.value("pointSize", 2.0f);
				if (!splat.path.empty())
					node.entity.set<SplatComponent>(splat);
				else
					LOG_WARN(
						"load_scene_file: node '%s' has a splat without a "
						"path",
						node.name.c_str());
			}

			if (n.contains("light"))
			{
				LightComponent light;
				if (json_to_light(n["light"], light))
					node.entity.set<LightComponent>(light);
				else
					LOG_WARN(
						"load_scene_file: node '%s' has unknown light type",
						node.name.c_str());
			}
		}

		// Parent links are authoritative. Rebuild ECS relationships and editor
		// order after all entities exist, including forward references.
		for (uint32_t i = 0; i < graph.nodes.size(); ++i)
		{
			if (!graph.set_parent(i, requestedParents[i]))
			{
				LOG_WARN(
					"load_scene_file: invalid parent for node '%s'; using root",
					graph.nodes[i].name.c_str());
				graph.set_parent(i, std::nullopt);
			}
		}
	}

	// Version 1 files: turn legacy light arrays into root light nodes.
	uint32_t legacyCount = 0;
	for (size_t i = 0; i < data.lights.directionals.size(); ++i)
	{
		const auto& d = data.lights.directionals[i];
		LightComponent l;
		l.type = LightType::Directional;
		l.color = d.color;
		l.intensity = d.intensity;
		graph.add_light_node("Directional Light " + std::to_string(i), l,
							 make_light_transform(d.position, d.direction));
		++legacyCount;
	}
	for (size_t i = 0; i < data.lights.points.size(); ++i)
	{
		const auto& p = data.lights.points[i];
		LightComponent l;
		l.type = LightType::Point;
		l.color = p.color;
		l.intensity = p.intensity;
		l.radius = p.radius;
		graph.add_light_node(
			"Point Light " + std::to_string(i), l,
			make_light_transform(p.position, glm::vec3(0.0f, -1.0f, 0.0f)));
		++legacyCount;
	}
	for (size_t i = 0; i < data.lights.spots.size(); ++i)
	{
		const auto& sp = data.lights.spots[i];
		LightComponent l;
		l.type = LightType::Spot;
		l.color = sp.color;
		l.intensity = sp.intensity;
		l.radius = sp.radius;
		l.innerConeAngle = sp.innerConeAngle;
		l.outerConeAngle = sp.outerConeAngle;
		graph.add_light_node("Spot Light " + std::to_string(i), l,
							 make_light_transform(sp.position, sp.direction));
		++legacyCount;
	}
	data.lights.directionals.clear();
	data.lights.points.clear();
	data.lights.spots.clear();
	if (legacyCount > 0)
		LOG_INFO("load_scene_file: converted %u legacy light(s) to nodes",
				 legacyCount);

	return true;
}
