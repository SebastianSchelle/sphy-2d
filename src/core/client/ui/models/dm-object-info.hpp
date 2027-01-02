#ifndef DM_OBJECT_INFO_HPP
#define DM_OBJECT_INFO_HPP

#include <RmlUi/Core/DataModelHandle.h>
#include <std-inc.hpp>

namespace ui
{

/** Row of a table */
struct ObjectInfoRow
{
    string label;
    string value;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        if (auto handle = constructor.RegisterStruct<ObjectInfoRow>())
        {
            handle.RegisterMember("label", &ObjectInfoRow::label);
            handle.RegisterMember("value", &ObjectInfoRow::value);
        }
        constructor.RegisterArray<vector<ObjectInfoRow>>();
    }
};

/** Item inside of the object, e.g. ore */
struct ObjectInfoItem
{
    string icon;  // path, relative to the documents
    string name;
    string value;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        if (auto handle = constructor.RegisterStruct<ObjectInfoItem>())
        {
            handle.RegisterMember("icon", &ObjectInfoItem::icon);
            handle.RegisterMember("name", &ObjectInfoItem::name);
            handle.RegisterMember("value", &ObjectInfoItem::value);
        }
        constructor.RegisterArray<vector<ObjectInfoItem>>();
    }
};

/** Info window of a selected asteroid, wreck or item */
struct DmObjectInfo
{
    string title;  // of the window
    string name;
    string description;
    string icon;  // may be empty
    vector<ObjectInfoRow> rows;
    string itemsTitle = "[objectinfo.composition]";
    vector<ObjectInfoItem> items;

    static void RegisterType(Rml::DataModelConstructor& constructor)
    {
        ObjectInfoRow::RegisterType(constructor);
        ObjectInfoItem::RegisterType(constructor);
        if (auto handle = constructor.RegisterStruct<DmObjectInfo>())
        {
            handle.RegisterMember("name", &DmObjectInfo::name);
            handle.RegisterMember("description", &DmObjectInfo::description);
            handle.RegisterMember("icon", &DmObjectInfo::icon);
            handle.RegisterMember("rows", &DmObjectInfo::rows);
            handle.RegisterMember("itemsTitle", &DmObjectInfo::itemsTitle);
            handle.RegisterMember("items", &DmObjectInfo::items);
        }
    }
};

}  // namespace ui

#endif
