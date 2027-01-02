#ifndef WIDGETS_HPP
#define WIDGETS_HPP

#include "RmlUi/Core/DataModelHandle.h"
#include "event-listener.hpp"
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>
#include <algorithm>
#include <std-inc.hpp>
#include <unordered_map>

namespace ui
{
namespace widget
{

struct Button
{
    string id = "btn0";
    string args = "";
    string label = "Btn0";
    string tooltip = "";
    string icon = "";  // only for holoiconbutton
    bool disabled = false;
    OnClickClb onClick = nullptr;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        if (auto handle = constructor.RegisterStruct<Button>())
        {
            handle.RegisterMember("id", &Button::id);
            handle.RegisterMember("args", &Button::args);
            handle.RegisterMember("label", &Button::label);
            handle.RegisterMember("tooltip", &Button::tooltip);
            handle.RegisterMember("icon", &Button::icon);
            handle.RegisterMember("disabled", &Button::disabled);
        }
    }
};

struct Checkbox
{
    string id;
    string label;
    string tooltip;
    bool checked = false;
    bool disabled = false;
    OnChangeClb onChange;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        if (auto handle = constructor.RegisterStruct<Checkbox>())
        {
            handle.RegisterMember("id", &Checkbox::id);
            handle.RegisterMember("label", &Checkbox::label);
            handle.RegisterMember("tooltip", &Checkbox::tooltip);
            handle.RegisterMember("checked", &Checkbox::checked);
            handle.RegisterMember("disabled", &Checkbox::disabled);
        }
    }
};

struct SelectOption
{
    string value;
    string label;
};

/** Dropdown list, the value is the one of the selected option */
struct Select
{
    string id;
    string tooltip;
    string value;
    vector<SelectOption> options;
    bool disabled = false;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        if (auto handle = constructor.RegisterStruct<SelectOption>())
        {
            handle.RegisterMember("value", &SelectOption::value);
            handle.RegisterMember("label", &SelectOption::label);
        }
        constructor.RegisterArray<vector<SelectOption>>();
        if (auto handle = constructor.RegisterStruct<Select>())
        {
            handle.RegisterMember("id", &Select::id);
            handle.RegisterMember("tooltip", &Select::tooltip);
            handle.RegisterMember("value", &Select::value);
            handle.RegisterMember("options", &Select::options);
            handle.RegisterMember("disabled", &Select::disabled);
        }
    }
};

template <class T> struct RadioOption
{
    T value;
    string valStr;
    string label;
    string tooltip;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        if (auto handle = constructor.RegisterStruct<RadioOption>())
        {
            handle.RegisterMember("label", &RadioOption::label);
            handle.RegisterMember("value", &RadioOption::valStr);
            handle.RegisterMember("tooltip", &RadioOption::tooltip);
        }
    }
};

template <class T> struct RadioButtons
{
    string id;
    string label;
    string tooltip;
    vector<RadioOption<T>> options;
    string value;
    bool disabled = false;
    unordered_map<string, T> values;
    OnChangeClb onChange;

    void initOptions()
    {
        values.clear();
        values.reserve(options.size());
        for (auto& option : options)
        {
            values.emplace(option.valStr, option.value);
        }
    }

    T getSelectedValue()
    {
        if (auto it = values.find(value); it != values.end())
        {
            return it->second;
        }
        return T{};
    }

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        RadioOption<T>::RegisterType(constructor);
        constructor.RegisterArray<vector<RadioOption<T>>>();
        if (auto handle = constructor.RegisterStruct<RadioButtons>())
        {
            handle.RegisterMember("id", &RadioButtons::id);
            handle.RegisterMember("label", &RadioButtons::label);
            handle.RegisterMember("tooltip", &RadioButtons::tooltip);
            handle.RegisterMember("options", &RadioButtons::options);
            handle.RegisterMember("disabled", &RadioButtons::disabled);
            handle.RegisterMember("value", &RadioButtons::value);
        }
    }
};

}  // namespace widget
}  // namespace ui

#endif