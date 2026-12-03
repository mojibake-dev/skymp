#pragma once

#include <cstdint>
#include <string>
#include <vector>

// A world object known by the data its scripts carry (ADR-063: what the
// data carries decides, never a name in code). The reads here are the
// game's own: each script attached to a reference, its class chain as the
// VM holds it (each class's property names and named states), and the shape
// table laid beside papyrus-scripts.txt (Data/Platform/papyrus-shapes.txt,
// one line a shape, "<shape>: <property> ... | <state> ..."). skymp5-client
// matches the two (src/sync/scriptShape.ts) through PuppetApi's
// getScriptShapes and getShapeTable.
namespace ScriptShapes {

// one class of an attached script's chain
struct ClassShape
{
  std::string name;
  std::vector<std::string> properties;
  std::vector<std::string> states;
};

// one line of the shape table
struct Row
{
  std::string shape;
  std::vector<std::string> properties;
  std::vector<std::string> states;
};

// each script attached to the reference `formId`, its class chain from its
// own class up; none for no reference or no attached script
std::vector<std::vector<ClassShape>> Of(uint32_t formId);

// the shape table read again from Data/Platform/papyrus-shapes.txt (the
// admitted scripts' loader, FridaHooks.cpp LoadAdmittedScripts, calls it)
void Load();

// the shape table as last loaded
std::vector<Row> Table();

// one line of the table, or false for a line that is no row (a comment, a
// line without its two separators)
bool ParseRow(const std::string& line, Row& out);

}
