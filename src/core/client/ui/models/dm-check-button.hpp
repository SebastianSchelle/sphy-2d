#ifndef DM_CHECK_BUTTON_HPP
#define DM_CHECK_BUTTON_HPP

#include <RmlUi/Core/DataModelHandle.h>
#include <charconv>
#include <std-inc.hpp>

namespace ui
{

/** False if the text is no number, e.g. the argument of a button */
inline bool readNumber(const string& text, size_t& number)
{
    const auto* end = text.data() + text.size();
    return std::from_chars(text.data(), end, number).ptr == end
           && !text.empty();
}

/** Checkbox whose state is only changed by the model */
struct CheckButton
{
    string id;
    string args;
    bool checked = false;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        if (auto handle = constructor.RegisterStruct<CheckButton>())
        {
            handle.RegisterMember("id", &CheckButton::id);
            handle.RegisterMember("args", &CheckButton::args);
            handle.RegisterMember("checked", &CheckButton::checked);
        }
        constructor.RegisterArray<vector<CheckButton>>();
    }
};

}  // namespace ui

#endif
