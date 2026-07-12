#include "rook/compiler.hpp"
#include <algorithm>

namespace rook {
namespace {
// Names of SDL 3 in lower case, with the few that Castrel changes. The tests of Castrel compare
// this list with SDL. Letters and other single characters need no entry.
const std::vector<std::string> names{"enter",
                                     "escape",
                                     "backspace",
                                     "tab",
                                     "space",
                                     "capslock",
                                     "printscreen",
                                     "scrolllock",
                                     "pause",
                                     "insert",
                                     "home",
                                     "pageup",
                                     "delete",
                                     "end",
                                     "pagedown",
                                     "right",
                                     "left",
                                     "down",
                                     "up",
                                     "numlock",
                                     "left ctrl",
                                     "left shift",
                                     "left alt",
                                     "left gui",
                                     "right ctrl",
                                     "right shift",
                                     "right alt",
                                     "right gui",
                                     "shift",
                                     "ctrl",
                                     "alt",
                                     "f1",
                                     "f2",
                                     "f3",
                                     "f4",
                                     "f5",
                                     "f6",
                                     "f7",
                                     "f8",
                                     "f9",
                                     "f10",
                                     "f11",
                                     "f12",
                                     "f13",
                                     "f14",
                                     "f15",
                                     "f16",
                                     "f17",
                                     "f18",
                                     "f19",
                                     "f20",
                                     "f21",
                                     "f22",
                                     "f23",
                                     "f24",
                                     "keypad 0",
                                     "keypad 1",
                                     "keypad 2",
                                     "keypad 3",
                                     "keypad 4",
                                     "keypad 5",
                                     "keypad 6",
                                     "keypad 7",
                                     "keypad 8",
                                     "keypad 9",
                                     "keypad 00",
                                     "keypad 000",
                                     "keypad .",
                                     "keypad ,",
                                     "keypad /",
                                     "keypad *",
                                     "keypad -",
                                     "keypad +",
                                     "keypad =",
                                     "keypad enter",
                                     "keypad (",
                                     "keypad )",
                                     "keypad {",
                                     "keypad }",
                                     "keypad tab",
                                     "keypad backspace",
                                     "keypad a",
                                     "keypad b",
                                     "keypad c",
                                     "keypad d",
                                     "keypad e",
                                     "keypad f",
                                     "keypad xor",
                                     "keypad ^",
                                     "keypad %",
                                     "keypad <",
                                     "keypad >",
                                     "keypad &",
                                     "keypad &&",
                                     "keypad |",
                                     "keypad ||",
                                     "keypad :",
                                     "keypad #",
                                     "keypad space",
                                     "keypad @",
                                     "keypad !",
                                     "keypad memstore",
                                     "keypad memrecall",
                                     "keypad memclear",
                                     "keypad memadd",
                                     "keypad memsubtract",
                                     "keypad memmultiply",
                                     "keypad memdivide",
                                     "keypad +/-",
                                     "keypad clear",
                                     "keypad clearentry",
                                     "keypad binary",
                                     "keypad octal",
                                     "keypad decimal",
                                     "keypad hexadecimal",
                                     "keypad = (as400)",
                                     "application",
                                     "power",
                                     "execute",
                                     "help",
                                     "menu",
                                     "select",
                                     "stop",
                                     "again",
                                     "undo",
                                     "cut",
                                     "copy",
                                     "paste",
                                     "find",
                                     "mute",
                                     "volumeup",
                                     "volumedown",
                                     "alterase",
                                     "sysreq",
                                     "cancel",
                                     "clear",
                                     "prior",
                                     "return",
                                     "separator",
                                     "out",
                                     "oper",
                                     "clear / again",
                                     "crsel",
                                     "exsel",
                                     "thousandsseparator",
                                     "decimalseparator",
                                     "currencyunit",
                                     "currencysubunit",
                                     "modeswitch",
                                     "sleep",
                                     "wake",
                                     "channelup",
                                     "channeldown",
                                     "mediaplay",
                                     "mediapause",
                                     "mediarecord",
                                     "mediafastforward",
                                     "mediarewind",
                                     "mediatracknext",
                                     "mediatrackprevious",
                                     "mediastop",
                                     "eject",
                                     "mediaplaypause",
                                     "mediaselect",
                                     "ac new",
                                     "ac open",
                                     "ac close",
                                     "ac exit",
                                     "ac save",
                                     "ac print",
                                     "ac properties",
                                     "ac search",
                                     "ac home",
                                     "ac back",
                                     "ac forward",
                                     "ac stop",
                                     "ac refresh",
                                     "ac bookmarks",
                                     "softleft",
                                     "softright",
                                     "call",
                                     "endcall",
                                     "back",
                                     "esc",
                                     "nonusbackslash",
                                     "international 1",
                                     "international 2",
                                     "international 3",
                                     "international 4",
                                     "international 5",
                                     "international 6",
                                     "international 7",
                                     "international 8",
                                     "international 9",
                                     "language 1",
                                     "language 2",
                                     "language 3",
                                     "language 4",
                                     "language 5",
                                     "language 6",
                                     "language 7",
                                     "language 8",
                                     "language 9",
                                     "mouse1",
                                     "mouse2",
                                     "mouse3",
                                     "mouse4",
                                     "mouse5",
                                     "mouse.left",
                                     "mouse.middle",
                                     "mouse.right",
                                     "pointer"};
bool character(const std::string& text) {
    return !text.empty() &&
           std::ranges::count_if(text, [](unsigned char c) { return (c & 0xc0) != 0x80; }) == 1;
}
} // namespace
const std::vector<std::string>& keyNames() {
    return names;
}
std::string keyProblem(const std::string& given) {
    auto name = given;
    for (auto& c : name)
        if (c >= 'A' && c <= 'Z') c = char(c + 32);
    const bool place = name.starts_with("key.");
    const auto key = place ? name.substr(4) : name;
    // Keys that type nothing of their own, and names for either of two keys.
    const bool onlyPlace = key == "nonusbackslash" || key.starts_with("international ") ||
                           key.starts_with("language ");
    const bool either = key == "shift" || key == "ctrl" || key == "alt";
    const bool exists = character(key) || std::ranges::find(names, key) != names.end();
    if (exists && (place ? !either : !onlyPlace)) return {};
    if (!place && name.size() > 5 && name.starts_with("mouse") &&
        std::ranges::all_of(name.substr(5), [](char c) { return c >= '0' && c <= '9'; }))
        return {};
    std::string text = "there is no key named \"" + given + "\"";
    if (name.starts_with("gamepad.") || name.starts_with("pad"))
        return text + ". Read gamepads with gamepadDown() or an InputMap";
    // Names people know from other places.
    static const std::map<std::string, std::string> known{
        {"control", "ctrl"},       {"left control", "left ctrl"}, {"right control", "right ctrl"},
        {"lctrl", "left ctrl"},    {"rctrl", "right ctrl"},       {"lshift", "left shift"},
        {"rshift", "right shift"}, {"lalt", "left alt"},          {"ralt", "right alt"},
        {"spacebar", "space"},     {"click", "pointer"},          {"touch", "pointer"},
        {"tap", "pointer"},        {"mouseleft", "mouse.left"},   {"mouseright", "mouse.right"},
        {"cmd", "left gui"},       {"command", "left gui"},       {"windows", "left gui"},
        {"super", "left gui"}};
    if (exists) return text + ". Did you mean \"" + (place ? "" : "key.") + key + "\"?";
    auto plain = key;
    std::erase(plain, '_');
    std::string best;
    if (auto it = known.find(key); it != known.end()) best = it->second;
    for (auto& candidate : names) {
        if (!best.empty()) break;
        auto joined = candidate;
        std::erase(joined, ' ');
        if (joined == plain || "arrow" + joined == plain || joined + "arrow" == plain)
            best = candidate;
    }
    if (best.empty() && key.size() > 2) best = nearest(key, names);
    if (best.empty()) return text;
    return text + ". Did you mean \"" + (place ? "key." : "") + best + "\"?";
}
} // namespace rook
