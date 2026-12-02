#include "sceneGraph.h"

#include <algorithm>
#include <cmath>
#include <functional>

glm::mat4 colmap_to_y_up()
{
	glm::mat4 m{1.0f};
	m[1][1] = -1.0f;
	m[2][2] = -1.0f;
	return m;
}

const char* light_type_name(LightType type)
{
	switch (type)
	{
		case LightType::Directional:
			return "Directional";
		case LightType::Point:
			return "Point";
		case LightType::Spot:
			return "Spot";
	}
	return "Unknown";
}

glm::mat4 make_light_transform(const glm::vec3& position,
							   const glm::vec3& direction)
{
	float len2 = glm::dot(direction, direction);
	glm::vec3 forward = len2 > 1e-12f ? direction * (1.0f / std::sqrt(len2))
									  : glm::vec3(0.0f, -1.0f, 0.0f);
	glm::vec3 z = -forward;
	glm::vec3 up = std::abs(z.y) < 0.99f ? glm::vec3(0.0f, 1.0f, 0.0f)
										 : glm::vec3(1.0f, 0.0f, 0.0f);
	glm::vec3 x = glm::normalize(glm::cross(up, z));
	glm::vec3 y = glm::cross(z, x);

	glm::mat4 m{1.0f};
	m[0] = glm::vec4(x, 0.0f);
	m[1] = glm::vec4(y, 0.0f);
	m[2] = glm::vec4(z, 0.0f);
	m[3] = glm::vec4(position, 1.0f);
	return m;
}

static flecs::system create_transform_system(flecs::world& world)
{
	// The optional cascade term includes roots and orders parents before
	// children. Run explicitly after editor edits, rather than advancing the
	// world clock.

	return world
		.system<TransformComponent, const TransformComponent*>(
			"UpdateSceneTransforms")
		.kind(0)
		.term_at(0)
		.self()
		.term_at(1)
		.parent()
		.cascade()
		.optional()
		.each(
			[](TransformComponent& transform, const TransformComponent* parent)
			{
				transform.world =
					parent ? parent->world * transform.local : transform.local;
			});
}

SceneGraph::SceneGraph() : transformSystem_(create_transform_system(world)) {}

uint32_t SceneGraph::add_node(const std::string& name,
							  const glm::mat4& localTransform,
							  std::optional<uint32_t> meshIndex,
							  const std::string& modelPath,
							  uint32_t meshIndexInModel,
							  std::optional<uint32_t> parentId)
{
	uint32_t idx = static_cast<uint32_t>(nodes.size());

	SceneNode& node = push_node();
	node.name = name;
	node.transform().local = localTransform;
	node.transform().world = localTransform;
	if (meshIndex || !modelPath.empty())
		node.entity.set<MeshRef>({modelPath, meshIndexInModel, meshIndex});
	roots.push_back(idx);
	set_parent(idx, parentId);

	return idx;
}

uint32_t SceneGraph::add_light_node(const std::string& name,
									const LightComponent& light,
									const glm::mat4& localTransform,
									std::optional<uint32_t> parentId)
{
	uint32_t idx =
		add_node(name, localTransform, std::nullopt, {}, 0, parentId);
	nodes[idx].entity.set<LightComponent>(light);
	return idx;
}

bool SceneGraph::set_parent(uint32_t nodeIdx, std::optional<uint32_t> parentId)
{
	if (nodeIdx >= nodes.size() || (parentId && *parentId >= nodes.size()))
		return false;
	auto entity = nodes[nodeIdx].entity;
	if (parentId)
	{
		// Reject cycles before modifying either representation.
		for (auto ancestor = nodes[*parentId].entity; ancestor;
			 ancestor = ancestor.parent())
			if (ancestor == entity) return false;
	}
	auto& node = nodes[nodeIdx];
	auto& previous = node.parent ? nodes[*node.parent].children : roots;
	previous.erase(std::remove(previous.begin(), previous.end(), nodeIdx),
				   previous.end());
	node.parent = parentId;
	if (parentId)
	{
		node.entity.child_of(nodes[*parentId].entity);
		nodes[*parentId].children.push_back(nodeIdx);
	}
	else
	{
		node.entity.remove(flecs::ChildOf, flecs::Wildcard);
		roots.push_back(nodeIdx);
	}
	return true;
}

void SceneGraph::remove_node(uint32_t nodeIdx)
{
	if (nodeIdx >= nodes.size()) return;

	// Collect this node and all descendants (BFS)
	std::vector<uint32_t> toRemove;
	toRemove.push_back(nodeIdx);
	for (size_t i = 0; i < toRemove.size(); ++i)
		for (uint32_t child : nodes[toRemove[i]].children)
			toRemove.push_back(child);

	// Sort descending so we can erase from back to front
	std::sort(toRemove.begin(), toRemove.end(), std::greater<uint32_t>());

	// Detach the top-level node from its parent or roots
	auto& topNode = nodes[nodeIdx];
	if (topNode.parent.has_value())
	{
		auto& parentChildren = nodes[topNode.parent.value()].children;
		parentChildren.erase(
			std::remove(parentChildren.begin(), parentChildren.end(), nodeIdx),
			parentChildren.end());
	}
	else
	{
		roots.erase(std::remove(roots.begin(), roots.end(), nodeIdx),
					roots.end());
	}

	for (uint32_t idx : toRemove)
		if (nodes[idx].entity.is_alive()) nodes[idx].entity.destruct();

	// Erase nodes from back to front
	for (uint32_t idx : toRemove) nodes.erase(nodes.begin() + idx);

	// Build a remap table: old index -> new index
	// Since we removed sorted-descending, we can compute shifts
	auto compute_new_index = [&](uint32_t oldIdx) -> uint32_t
	{
		uint32_t shift = 0;
		for (uint32_t removed : toRemove)
			if (removed < oldIdx) ++shift;
		return oldIdx - shift;
	};

	// Fix up all parent/children indices and roots
	for (auto& node : nodes)
	{
		if (node.parent.has_value())
			node.parent = compute_new_index(node.parent.value());
		for (auto& child : node.children) child = compute_new_index(child);
	}
	for (auto& root : roots) root = compute_new_index(root);
}

SceneGraph::SceneGraph(SceneGraph&& other)
	: world(std::move(other.world)),
	  nodes(std::move(other.nodes)),
	  roots(std::move(other.roots)),
	  transformSystem_(other.transformSystem_)
{
	other.world = flecs::world();
	other.transformSystem_ = create_transform_system(other.world);
	other.nodes.clear();
	other.roots.clear();
}

SceneGraph& SceneGraph::operator=(SceneGraph&& other)
{
	if (this == &other) return *this;
	world = std::move(other.world);	 // releases this graph's old world
	nodes = std::move(other.nodes);
	roots = std::move(other.roots);
	transformSystem_ = other.transformSystem_;
	other.world = flecs::world();
	other.transformSystem_ = create_transform_system(other.world);
	other.nodes.clear();
	other.roots.clear();
	return *this;
}

SceneNode& SceneGraph::push_node()
{
	SceneNode& node = nodes.emplace_back();
	node.entity =
		world.entity().add<SceneNodeTag>().set<TransformComponent>({});
	return node;
}

void SceneGraph::clear()
{
	for (auto& node : nodes)
		if (node.entity.is_alive()) node.entity.destruct();
	nodes.clear();
	roots.clear();
}

glm::mat4 SceneGraph::parent_world_transform(uint32_t nodeIdx)
{
	if (nodeIdx >= nodes.size()) return glm::mat4{1.0f};
	update_world_transforms();
	auto parent = nodes[nodeIdx].entity.parent();
	const auto* transform =
		parent ? parent.try_get<TransformComponent>() : nullptr;
	return transform ? transform->world : glm::mat4{1.0f};
}

void SceneGraph::update_world_transforms() { transformSystem_.run(); }

void SceneGraph::collect_lights(LightEnvironment& env) const
{
	env.directionals.clear();
	env.points.clear();
	env.spots.clear();

	for (const auto& node : nodes)
	{
		const LightComponent* lp = node.entity.try_get<LightComponent>();
		if (!lp) continue;
		const LightComponent& l = *lp;

		glm::vec3 position = glm::vec3(node.transform().world[3]);
		// -Z axis, normalized so node scale never skews the direction.
		glm::vec3 zAxis = glm::vec3(node.transform().world[2]);
		float zLen2 = glm::dot(zAxis, zAxis);
		glm::vec3 direction = zLen2 > 1e-12f
								  ? -zAxis * (1.0f / std::sqrt(zLen2))
								  : glm::vec3(0.0f, -1.0f, 0.0f);

		switch (l.type)
		{
			case LightType::Directional:
			{
				DirectionalLight d;
				d.position = position;
				d.direction = direction;
				d.color = l.color;
				d.intensity = l.intensity;
				env.directionals.push_back(d);
				break;
			}
			case LightType::Point:
			{
				PointLight p;
				p.position = position;
				p.color = l.color;
				p.intensity = l.intensity;
				p.radius = l.radius;
				env.points.push_back(p);
				break;
			}
			case LightType::Spot:
			{
				SpotLight sp;
				sp.position = position;
				sp.direction = direction;
				sp.color = l.color;
				sp.intensity = l.intensity;
				sp.radius = l.radius;
				sp.innerConeAngle = l.innerConeAngle;
				sp.outerConeAngle = l.outerConeAngle;
				env.spots.push_back(sp);
				break;
			}
		}
	}
}
