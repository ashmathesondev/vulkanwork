#pragma once

#include <flecs.h>

#include <algorithm>
#include <glm/glm.hpp>
#include <vector>

struct Renderer;
struct DebugWindow;
struct Gizmo;

struct InspectorContext
{
	Renderer& renderer;
	DebugWindow& window;
	Gizmo& gizmo;
	glm::mat4 parentWorld{1.0f};
};

// Editor metadata lives on the ECS component type, not on individual objects.
// Register an editor once per world to make a new component editable.
struct ComponentInspector
{
	const char* label = nullptr;
	int order = 1000;
	void (*draw)(flecs::entity, InspectorContext&) = nullptr;
};

struct InspectorSection
{
	flecs::entity component;
	ComponentInspector editor;
};

// Collect before drawing so callbacks never run during ECS type iteration.
inline std::vector<InspectorSection> inspector_sections(flecs::entity entity)
{
	std::vector<InspectorSection> sections;
	if (!entity || !entity.is_alive()) return sections;
	entity.each(
		[&](flecs::id id)
		{
			if (id.is_pair()) return;
			auto component = entity.world().entity(id.raw_id());
			const auto* editor = component.try_get<ComponentInspector>();
			sections.push_back(
				{component, editor ? *editor : ComponentInspector{}});
		});
	std::sort(sections.begin(), sections.end(),
			  [](const auto& a, const auto& b)
			  {
				  if (a.editor.order != b.editor.order)
					  return a.editor.order < b.editor.order;
				  return a.component.id() < b.component.id();
			  });
	return sections;
}
