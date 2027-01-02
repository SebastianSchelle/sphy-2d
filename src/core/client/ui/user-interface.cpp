#include "user-interface.hpp"
#include "RmlUi/Core/ComputedValues.h"
#include "RmlUi/Core/DataModelHandle.h"
#include "RmlUi/Core/ElementDocument.h"
#include "RmlUi/Core/EventListener.h"
#include "RmlUi/Core/ID.h"
#include "RmlUi/Core/Input.h"
#include "config-manager.hpp"
#include "dm-if.hpp"
#include "dm-window.hpp"
#include "document-stack.hpp"
#include "event-listener.hpp"
#include "ptr-handle.hpp"
#include <GLFW/glfw3.h>
#include <RmlUi/Debugger.h>
#include <iomanip>
#include <limits>
#include <render-engine.hpp>
#include <sstream>
#include <string>
#include <work-distributor.hpp>

namespace ui
{

// Repetition while a direction is held [us]
static constexpr long NAVIGATION_DELAY = 400000;
static constexpr long NAVIGATION_INTERVAL = 100000;

class ChatInputChangeListener final : public Rml::EventListener
{
  public:
    explicit ChatInputChangeListener(UserInterface* ui) : ui(ui) {}

    void ProcessEvent(Rml::Event& event) override
    {
        if (event != Rml::EventId::Change)
        {
            return;
        }
        if (!event.GetParameter<bool>("linebreak", false))
        {
            return;
        }
        if (ui)
        {
            ui->submitChatInput();
        }
    }

  private:
    UserInterface* ui;
};

void ChatData::addMessage(const ChatMessage& message)
{
    if (messages.size() > 50)
    {
        messages.erase(messages.begin());
    }
    messages.push_back(message);
    const auto tod = message.timestamp.time_of_day();
    std::ostringstream timeStream;
    timeStream << std::setfill('0') << std::setw(2) << tod.hours() << ":"
               << std::setw(2) << tod.minutes() << ":" << std::setw(2)
               << tod.seconds();
    messages.back().timestampText = timeStream.str();
}

UserInterface::UserInterface(cfg::ConfigManager& config,
                             ecs::PtrHandle* ptrHandle)
    : config(config), tabPanelStrategic(this, "tab-panel-strategic"),
      tabPanelTactical(this, "tab-panel-tactical"),
      menuStack([this](const string& id) { showDocument(id); },
                [this](const string& id) { hideDocument(id); },
                [this](const string& id) { return docVisible(id); }),
      ptrHandle(ptrHandle), dmIf(ptrHandle)
{
    chatData.currMsgTarget = "all";
}

UserInterface::~UserInterface() = default;

void UserInterface::setChatCmdHistoryMax(unsigned maxHistoryEntries)
{
    maxCmdHistoryEntries = maxHistoryEntries;
}

bool UserInterface::init(glm::ivec2 windowSize, float displayScale)
{
    rmlContext = Rml::CreateContext("default",
                                    Rml::Vector2i(windowSize.x, windowSize.y));
    if (!rmlContext)
    {
        LG_E("Failed to create RmlUI context");
        return false;
    }
    emptyDocument = rmlContext->CreateDocument();
    dmIf.init(rmlContext);

    // Init Rml debugger
    // Always available, can be switched on in the debug panel
    Rml::Debugger::Initialise(rmlContext);
    setRmlDebuggerVisible(CFG_BOOL(config, 0.0f, "debug", "rml-dbg"));
    // Load default font
    if (!Rml::LoadFontFace("modules/engine/assets/ui/Roboto-Regular.ttf"))
    {
        LG_E("Failed to load default font");
        return false;
    }
    if (!Rml::LoadFontFace("modules/engine/assets/ui/Roboto-Bold.ttf"))
    {
        LG_E("Failed to load default font");
        return false;
    }
    if (!Rml::LoadFontFace("modules/engine/assets/ui/Roboto-Light.ttf"))
    {
        LG_E("Failed to load default font");
        return false;
    }
    if (!Rml::LoadFontFace("modules/engine/assets/ui/Roboto-Italic.ttf"))
    {
        LG_E("Failed to load default font");
        return false;
    }

    // Load mod loading ui. This UI is always needed from the start.
    UiDocHandle modLoadingHandle =
        loadDocument("mod-loading", "modules/engine/assets/ui/mod-loading.rml");
    if (!modLoadingHandle.isValid())
    {
        LG_E("Failed to load mod loading ui");
        return false;
    }

    uiScale = CFG_FLOAT(config, 1.0f, "ui", "scale");
    setDimensions(windowSize, displayScale);

    dmIf.setupDataModels();
    setupChatDataModel();
    tabPanelStrategic.init();
    tabPanelTactical.init();
    // Test tab panel
    tabPanelStrategic.addTab("Object Info", "mp-obj-info");
    tabPanelStrategic.addTab("Faction Assets", "faction-assets");
    tabPanelStrategic.addTab("Relations", "relations");
    tabPanelTactical.addTab("Object Info", "mp-obj-info");

    // Test add some input events
    userInput.addEvent(InputEvent::Environment::General,
                       "Test Key",
                       "Test Key",
                       InputEvent::Key{
                           .key = GLFW_KEY_G,
                           .modifiers = 0,
                           .action = GLFW_PRESS,
                           .callback =
                               [this](const InputEvent::EventData& eventData)
                           {
                               LG_D("Test Key pressed");
                               return true;
                           },
                       });

    userInput.addEvent(InputEvent::Environment::General,
                       "Test Key Release",
                       "Test Key Release",
                       InputEvent::Key{
                           .key = GLFW_KEY_G,
                           .modifiers = 0,
                           .action = GLFW_RELEASE,
                           .callback =
                               [this](const InputEvent::EventData& eventData)
                           {
                               LG_D("Test Key released");
                               return true;
                           },
                       });

    return true;
}

bool UserInterface::postInit()
{
    dmIf.postInit();
    return true;
}

void UserInterface::update()
{
    static tim::Timepoint lastUpdateTime = tim::getCurrentTimeU();
    static int i = 0;
    rmlContext->Update();
    updateNavigation();
    if (focusChatInputOnNextUpdate && chatOpen)
    {
        focusChatInput();
        focusChatInputOnNextUpdate = false;
    }
    if (scrollChatOnNextUpdate)
    {
        scrollChatToBottom();
        scrollChatOnNextUpdate = false;
    }
}

void UserInterface::addChatMessage(const ChatMessage& message)
{
    chatData.addMessage(message);
    if (enableScrollDown)
    {
        rmlModelChat.DirtyVariable("messages");
        scrollChatOnNextUpdate = true;
    }
}

void UserInterface::addSystemMessage(const string& message)
{
    addChatMessage({"system", message, "me", tim::getCurrentTimeU()});
}

bool UserInterface::processMouseMove(glm::ivec2 mousePos, int keyMod)
{
    mouseOverUi = !rmlContext->ProcessMouseMove(mousePos.x, mousePos.y, keyMod);
    return mouseOverUi;
}

bool UserInterface::processMouseButtonDown(int button, int keyMod)
{
    if (button >= 3)
    {
        LG_E("Button index out of range");
        return false;
    }
    // Rml: true = mouse not interacting with any element (e.g. click missed
    // UI).
    const bool mouse_not_on_ui =
        rmlContext->ProcessMouseButtonDown(button, keyMod);
    mouseDownInteract[button] = !mouse_not_on_ui;

    if (button == 0 && mouse_not_on_ui && rmlContext)
    {
        if (Rml::Element* focused = rmlContext->GetFocusElement())
        {
            focused->Blur();
        }
    }

    return mouseDownInteract[button];
}

bool UserInterface::processMouseButtonUp(int button, int keyMod)
{
    if (button >= 3)
    {
        LG_E("Button index out of range");
        return false;
    }
    mouseUpInteract[button] = !rmlContext->ProcessMouseButtonUp(button, keyMod);
    return mouseUpInteract[button];
}

bool UserInterface::processKeyDown(Rml::Input::KeyIdentifier key)
{
    if (chatOpen && chatData.currMsgTarget == "cmd" && isChatInputFocused())
    {
        if (key == Rml::Input::KI_UP || key == Rml::Input::KI_DOWN)
        {
            if (handleCmdHistoryKey(key))
            {
                return false;
            }
        }
    }
    return rmlContext->ProcessKeyDown(Rml::Input::KeyIdentifier(key), 0);
}

bool UserInterface::processKeyUp(Rml::Input::KeyIdentifier key)
{
    return rmlContext->ProcessKeyUp(Rml::Input::KeyIdentifier(key), 0);
}

bool UserInterface::isMouseInteracting()
{
    return rmlContext->IsMouseInteracting();
}

bool UserInterface::processMouseWheel(int delta, int keyMod)
{
    float wheel = -delta * 1.0f;
    mouseWheelInteract = !rmlContext->ProcessMouseWheel(wheel, keyMod);
    return mouseWheelInteract;
}

void UserInterface::setDimensions(glm::ivec2 windowSize, float displayScale)
{
    rmlContext->SetDensityIndependentPixelRatio(uiScale * displayScale);
    rmlContext->SetDimensions(Rml::Vector2i(windowSize.x, windowSize.y));
}

void UserInterface::processTextInput(Rml::Character codepoint)
{
    rmlContext->ProcessTextInput(codepoint);
}

void UserInterface::setNavigationActive(bool active)
{
    if (navigationActive == active)
    {
        return;
    }
    if (auto* menu = getNavigationMenu(); menu && !active)
    {
        menu->Focus();
    }
    navigationActive = active;
}

Rml::ElementDocument* UserInterface::getNavigationMenu()
{
    return navigationActive && menuStack.isOpen()
               ? getDocument(menuStack.topId())
               : nullptr;
}

bool UserInterface::focusMenuElement()
{
    auto* menu = getNavigationMenu();
    if (!menu)
    {
        return false;
    }
    const auto hasFocus = [this, menu]()
    {
        const auto* focused = rmlContext->GetFocusElement();
        return focused && focused != menu && focused->GetOwnerDocument() == menu
               && focused->GetComputedValues().tab_index()
                      == Rml::Style::TabIndex::Auto;
    };
    if (hasFocus())
    {
        return true;
    }
    // The previous element of this menu, if there is one. The mouse focuses the
    // text inside of a button, so look for the button around it.
    const auto focusAround = [menu](Rml::Element* element)
    {
        for (; element && element != menu; element = element->GetParentNode())
        {
            if (element->GetComputedValues().tab_index()
                == Rml::Style::TabIndex::Auto)
            {
                element->Focus(true);
                return;
            }
        }
    };
    focusAround(menu->GetFocusLeafNode());
    if (auto* hovered = rmlContext->GetHoverElement();
        !hasFocus() && hovered && hovered->GetOwnerDocument() == menu)
    {
        focusAround(hovered);
    }
    if (!hasFocus())
    {
        menu->Focus(true);
        rmlContext->ProcessKeyDown(Rml::Input::KI_DOWN, 0);
    }
    return hasFocus();
}

void UserInterface::startNavigation(Rml::Input::KeyIdentifier direction)
{
    navigationKey = direction;
    nextNavigation = tim::nowU() + NAVIGATION_DELAY;
    if (focusMenuElement())
    {
        rmlContext->ProcessKeyDown(direction, 0);
    }
}

void UserInterface::stopNavigation(Rml::Input::KeyIdentifier direction)
{
    if (navigationKey == direction)
    {
        navigationKey.reset();
    }
}

void UserInterface::confirmNavigation()
{
    if (focusMenuElement())
    {
        rmlContext->ProcessKeyDown(Rml::Input::KI_RETURN, 0);
    }
}

void UserInterface::updateNavigation()
{
    if (!focusMenuElement() || !navigationKey)
    {
        return;
    }
    const auto now = tim::nowU();
    if (now >= nextNavigation)
    {
        nextNavigation = now + NAVIGATION_INTERVAL;
        rmlContext->ProcessKeyDown(*navigationKey, 0);
    }
}

void UserInterface::render()
{
    rmlContext->Render();
}

UiDocHandle UserInterface::loadDocument(const std::string& name,
                                        const std::string& documentPath)
{
    Rml::ElementDocument* document = rmlContext->LoadDocument(documentPath);
    if (!document)
    {
        return UiDocHandle::Invalid();
    }
    UiDocHandle handle = rmlDocLib.addItem(name, document);

    if (name == "chat")
    {
        chatInputChangeListener =
            std::make_unique<ChatInputChangeListener>(this);
        if (Rml::Element* input = document->GetElementById("chat-input"))
        {
            input->AddEventListener(
                Rml::EventId::Change, chatInputChangeListener.get(), false);
        }
        else
        {
            LG_W("chat-input not found; Enter-to-send disabled");
            chatInputChangeListener.reset();
        }
    }

    return handle;
}

void UserInterface::unloadDocument(UiDocHandle handle)
{
    auto doc = rmlDocLib.getItem(handle);
    if (!doc)
    {
        return;
    }

    const UiDocHandle chatHandle = rmlDocLib.getHandle("chat");
    if (chatHandle.isValid() && handle.value() == chatHandle.value()
        && chatInputChangeListener)
    {
        if (Rml::Element* input = (*doc)->GetElementById("chat-input"))
        {
            input->RemoveEventListener(
                Rml::EventId::Change, chatInputChangeListener.get(), false);
        }
        chatInputChangeListener.reset();
    }

    rmlContext->UnloadDocument(*doc);
}

bool UserInterface::loadFont(const std::string& fontPath)
{
    return Rml::LoadFontFace(fontPath);
}

void UserInterface::showDocument(UiDocHandle handle)
{
    auto doc = rmlDocLib.getItem(handle);
    if (doc && !(*doc)->IsVisible())
    {
        LG_D("Showing document: {}", (*doc)->GetTitle());
        // With the controller, go on with the last used element
        (*doc)->Show(Rml::ModalFlag::None,
                     navigationActive ? Rml::FocusFlag::Keep
                                      : Rml::FocusFlag::Auto);
    }
}

void UserInterface::showDocument(const string& documentId)
{
    auto doc = rmlDocLib.getHandle(documentId);
    if (doc.isValid())
    {
        showDocument(doc);
    }
    else
    {
        LG_W("Document not found: {}", documentId);
    }
}


Rml::ElementDocument* UserInterface::getDocument(UiDocHandle handle)
{
    auto doc = rmlDocLib.getItem(handle);
    if (doc)
    {
        return *doc;
    }
    return nullptr;
}

Rml::ElementDocument* UserInterface::getDocument(const string& documentId)
{
    auto doc = rmlDocLib.getHandle(documentId);
    if (doc.isValid())
    {
        return getDocument(doc);
    }
    else
    {
        LG_W("Document not found: {}", documentId);
        return nullptr;
    }
}

void UserInterface::hideDocument(UiDocHandle handle)
{
    auto doc = rmlDocLib.getItem(handle);
    if (doc && (*doc)->IsVisible())
    {
        LG_D("Hiding document: {}", (*doc)->GetTitle());
        (*doc)->Hide();
        releaseHiddenFocus();
    }
}

void UserInterface::releaseHiddenFocus()
{
    // Without another document, rml keeps the focus. Keys of the game, like
    // space, would click the hidden button.
    const auto* focused = rmlContext->GetFocusElement();
    const auto* doc = focused ? focused->GetOwnerDocument() : nullptr;
    if (doc && !doc->IsVisible() && emptyDocument)
    {
        emptyDocument->Focus();
    }
}

void UserInterface::hideDocument(const string& documentId)
{
    auto doc = rmlDocLib.getHandle(documentId);
    if (doc.isValid())
    {
        hideDocument(doc);
    }
    else
    {
        LG_W("Document not found: {}", documentId);
    }
}


bool UserInterface::docVisible(UiDocHandle handle)
{
    auto doc = rmlDocLib.getItem(handle);
    return doc && (*doc)->IsVisible();
}

bool UserInterface::docVisible(const string& documentId)
{
    auto doc = rmlDocLib.getHandle(documentId);
    if (doc.isValid())
    {
        return docVisible(doc);
    }
    else
    {
        LG_W("Document not found: {}", documentId);
        return false;
    }
}


void UserInterface::hideAllDocuments()
{
    for (auto& doc : rmlDocLib.getItems())
    {
        (*doc)->Hide();
    }
    releaseHiddenFocus();
    menuStack.clear();
    chatOpen = false;
    debugOpen = false;
    tabListStrategicOpen = false;
    tabListMap = false;
    // Independent of the view
    updateDebugInfoVisibility();
}

UiDocHandle UserInterface::getDocumentHandle(const std::string& name)
{
    return rmlDocLib.getHandle(name);
}

Rml::DataModelConstructor UserInterface::getDataModel(const std::string& name)
{
    auto modelConstructor = rmlContext->GetDataModel(name);
    if (modelConstructor)
    {
        return modelConstructor;
    }
    else
    {
        modelConstructor = rmlContext->CreateDataModel(name);
        if (modelConstructor)
        {
            return modelConstructor;
        }
        LG_E("Failed to create data model: {}", name);
        return Rml::DataModelConstructor();
    }
}

con::ItemLib<Rml::ElementDocument*>::Handle
UserInterface::getHandle(const string& name)
{
    auto handle = rmlDocLib.getHandle(name);
    if (!handle.isValid())
    {
        LG_E("Could not find ui document {}", name);
    }
    return handle;
}

void UserInterface::menuShow()
{
    if (menuStack.size())
    {
        menuStack.show();
    }
    else
    {
        menuStack.pushDocument("menu-root", "[menu.title]");
        dmIf.menu.title = menuStack.extra();
        dmIf.hMenu.DirtyAllVariables();
    }
}

void UserInterface::menuHide()
{
    menuStack.hide();
}

void UserInterface::menuPush(const string& id, const string& title)
{
    menuStack.pushDocument(id, title);
    dmIf.menu.title = menuStack.extra();
    dmIf.hMenu.DirtyAllVariables();
}

void UserInterface::setInGame(bool inGame)
{
    dmIf.menu.data.inGame = inGame;
    dmIf.hMenu.DirtyAllVariables();
}

void UserInterface::tipsShow()
{
    showDocument("tips");
}

void UserInterface::tipsHide()
{
    hideDocument("tips");
}

void UserInterface::shipInfoShow()
{
    auto doc = getDocument("ship-info");
    if (doc && !doc->IsVisible())
    {
        doc->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
    }
}

void UserInterface::shipInfoHide()
{
    hideDocument("ship-info");
}

void UserInterface::setShipInfo(ShipInfoValues&& values)
{
    dmIf.shipInfo.data.setValues(std::move(values), tim::nowU());
    dmIf.hShipInfo.DirtyVariable("win");
}

void UserInterface::setCollectFilter(DmCollectFilter::Values&& values)
{
    dmIf.collectFilter.data.setValues(std::move(values), tim::nowU());
    dmIf.hCollectFilter.DirtyVariable("win");
}

void UserInterface::setObjectInfo(std::optional<DmObjectInfo>&& values)
{
    auto* doc = getDocument("object-info");
    if (!doc)
    {
        return;
    }
    if (!values)
    {
        if (doc->IsVisible())
        {
            doc->Hide();
        }
        return;
    }
    dmIf.objectInfo.title = values->title;
    dmIf.objectInfo.data = std::move(*values);
    dmIf.hObjectInfo.DirtyVariable("win");
    if (!doc->IsVisible())
    {
        doc->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
    }
}

void UserInterface::shipTaskShow()
{
    if (auto* doc = getDocument("ship-task"))
    {
        doc->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
        doc->PullToFront();
    }
}

void UserInterface::shipTaskHide()
{
    hideDocument("ship-task");
}

void UserInterface::collectFilterShow()
{
    if (auto* doc = getDocument("collect-filter"))
    {
        doc->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
        doc->PullToFront();
    }
}

void UserInterface::collectFilterHide()
{
    hideDocument("collect-filter");
}

string UserInterface::getHoveredTooltip() const
{
    for (auto* element = rmlContext->GetHoverElement(); element;
         element = element->GetParentNode())
    {
        if (element->HasAttribute("tooltip"))
        {
            return element->GetAttribute<Rml::String>("tooltip", "");
        }
    }
    return "";
}

void UserInterface::setTooltip(const vec2& pos, vector<string>&& lines)
{
    auto* doc = getDocument("tooltip");
    if (!doc)
    {
        return;
    }
    if (lines.empty())
    {
        if (doc->IsVisible())
        {
            doc->Hide();
        }
        return;
    }
    if (lines != dmIf.tooltip.lines)
    {
        dmIf.tooltip.lines = std::move(lines);
        dmIf.hTooltip.DirtyVariable("lines");
    }
    if (!doc->IsVisible())
    {
        doc->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
        rmlContext->Update();  // for the size
    }
    constexpr float kOffset = 16.0f;  // the pointer does not cover the text
    const auto screen = rmlContext->GetDimensions();
    const auto place = [](float pointer, float size, float max)
    {
        return pointer + kOffset + size <= max
                   ? pointer + kOffset
                   : std::max(0.0f, pointer - size - 4.0f);
    };
    const float left = place(pos.x, doc->GetOffsetWidth(), (float)screen.x);
    const float top = place(pos.y, doc->GetOffsetHeight(), (float)screen.y);
    doc->SetProperty("left", std::to_string((int)left) + "px");
    doc->SetProperty("top", std::to_string((int)top) + "px");
}

void UserInterface::interactShow(const vec2& pos, vector<InteractEntry> entries)
{
    if (entries.empty())
    {
        interactHide();
        return;
    }
    interactEntries = std::move(entries);
    auto& buttons = dmIf.interact.data.entries;
    buttons.clear();
    for (size_t i = 0; i < interactEntries.size(); ++i)
    {
        buttons.push_back({.id = kInteractEntryId,
                           .args = std::to_string(i),
                           .label = interactEntries[i].label});
    }
    dmIf.hInteract.DirtyAllVariables();

    showDocument("interact");
    auto doc = getDocument("interact");
    auto win = doc ? doc->GetElementById("window") : nullptr;
    if (win)
    {
        // The size depends on the entries. Keep all of them on the screen
        rmlContext->Update();
        const auto screen = rmlContext->GetDimensions();
        const int left = std::max(
            0, std::min((int)pos.x, screen.x - (int)win->GetOffsetWidth()));
        const int top = std::max(
            0, std::min((int)pos.y, screen.y - (int)win->GetOffsetHeight()));
        win->SetProperty("left", std::to_string(left) + "px");
        win->SetProperty("top", std::to_string(top) + "px");
    }
}

void UserInterface::interactHide()
{
    hideDocument("interact");
}

void UserInterface::interactTrigger(size_t index)
{
    interactHide();
    if (index < interactEntries.size() && interactEntries[index].action)
    {
        // Copy: the action may open another menu and replace the entries
        auto action = interactEntries[index].action;
        action();
    }
}

void UserInterface::hideTabListMap()
{
    hideDocument(rmlDocLib.getHandle("tab-list-map"));
    tabListMap = false;
}

void UserInterface::showTabListMap()
{
    if (!tabListMap)
    {
        showDocument(rmlDocLib.getHandle("tab-list-map"));
        tabListMap = true;
    }
}

void UserInterface::setupViewModeUi(gfx::GameViewMode viewMode)
{
    hideAllDocuments();
    switch (viewMode)
    {
        case gfx::GameViewMode::Map:
        {
            const string& currentTab =
                tabPanelStrategic.getCurrentTabDocumentId();
            if (tabPanelTactical.hasTab(currentTab))
            {
                showDocument(currentTab);
            }
            showTabListMap();
        }
        break;
        case gfx::GameViewMode::ThirdPerson:
        {
        }
        break;
        case gfx::GameViewMode::Menu:
        {
            menuShow();
        }
        break;
        case gfx::GameViewMode::AtlasDebug:
        {
            showDocument(getDocumentHandle("atlas-debug-menu"));
        }
        break;
        case gfx::GameViewMode::ModdingTools:
        {
            showDocument(getDocumentHandle("modding-tools-obj"));
            showDocument(getDocumentHandle("modding-tools-menu"));
        }
        break;
        case gfx::GameViewMode::Connecting:
        {
            showDocument(getDocumentHandle("connecting"));
        }
        break;
        default:
            break;
    }
}

void UserInterface::updateMenuTitle()
{
    if (menuStack.size())
    {
        dmIf.menu.title = menuStack.extra();
        dmIf.hMenu.DirtyAllVariables();
    }
}

void UserInterface::processMenuKey(bool allowClose)
{
    if (menuStack.isOpen())
    {
        menuStack.popDocument(allowClose);
        updateMenuTitle();
    }
    else
    {
        menuShow();
    }
}

void UserInterface::onMenuBack(Rml::DataModelHandle handle,
                               Rml::Event& event,
                               const Rml::VariantList& args)
{
    menuStack.popDocument();
    updateMenuTitle();
}

void UserInterface::onPrint(Rml::DataModelHandle handle,
                            Rml::Event& event,
                            const Rml::VariantList& args)
{
    if (args.size() > 1)
    {
        try
        {
            std::string target = args[0].Get<std::string>();
            std::string message = args[1].Get<std::string>();
            if (target == "debug")
            {
                LG_D("UI: {}", message);
            }
            else if (target == "info")
            {
                LG_I("UI: {}", message);
            }
            else if (target == "warning")
            {
                LG_W("UI: {}", message);
            }
            else if (target == "error")
            {
                LG_E("UI: {}", message);
            }
        }
        catch (const std::exception& e)
        {
            LG_E("UI: {}", e.what());
        }
        catch (...)
        {
            LG_E("UI: Unknown error");
        }
    }
}

void UserInterface::toggleChat()
{
    if (chatOpen)
    {
        // If chat input is focused, explicitly blur it before hiding the panel.
        // Otherwise hidden input can keep keyboard focus.
        if (rmlContext)
        {
            Rml::Element* el = rmlContext->GetFocusElement();
            while (el)
            {
                if (el->GetId() == "chat-input")
                {
                    el->Blur();
                    break;
                }
                el = el->GetParentNode();
            }
        }
        hideDocument(rmlDocLib.getHandle("chat"));
        chatOpen = false;
        focusChatInputOnNextUpdate = false;
    }
    else
    {
        showDocument(rmlDocLib.getHandle("chat"));
        chatOpen = true;
        enableScrollDown = true;
        scrollChatOnNextUpdate = true;
        focusChatInputOnNextUpdate = true;
    }
}

void UserInterface::toggleDebug()
{
    if (debugOpen)
    {
        hideDocument(rmlDocLib.getHandle("debug"));
        debugOpen = false;
    }
    else
    {
        showDocument(rmlDocLib.getHandle("debug"));
        debugOpen = true;
    }
}

void UserInterface::setDebugValues(DebugValues&& values)
{
    dmIf.debug.data.values = std::move(values);
    dmIf.hDebug.DirtyVariable("win");
}

void UserInterface::updateDebugInfoVisibility()
{
    if (Rml::ElementDocument* doc = getDocument("debug-info"))
    {
        if (dmIf.debug.data.info.checked)
        {
            // Must not take the focus from other windows
            doc->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
        }
        else
        {
            doc->Hide();
        }
    }
}

bool UserInterface::isRmlDebuggerVisible() const
{
    // Rml::Debugger::IsVisible() is only correct after the first update
    return rmlDebuggerVisible;
}

void UserInterface::setRmlDebuggerVisible(bool visible)
{
    rmlDebuggerVisible = visible;
    Rml::Debugger::SetVisible(visible);
}

void UserInterface::scrollChatToBottom()
{
    if (!rmlContext)
    {
        return;
    }

    auto chatDoc = rmlDocLib.getHandle("chat");
    if (!chatDoc.isValid())
    {
        return;
    }
    auto doc = rmlDocLib.getItem(chatDoc);
    if (doc)
    {
        auto chatElement = (*doc)->GetElementById("chat-scroll");
        if (chatElement)
        {
            chatElement->SetScrollTop(std::numeric_limits<float>::max());
        }
    }
}

void UserInterface::addPageEvents(const string& id, PageEventListener& listener)
{
    auto handle = rmlDocLib.getHandle(id);
    if (!handle.isValid())
    {
        LG_E("Failed to add page events. Document not found {}", id);
        return;
    }
    Rml::ElementDocument** doc = rmlDocLib.getItem(handle);
    if (!doc)
    {
        LG_E("Failed to add page events. Document not found {}", id);
        return;
    }
    (*doc)->AddEventListener(Rml::EventId::Show, &listener, true);
}

void UserInterface::setupChatDataModel()
{
    auto chatConstructor = getDataModel("chat");

    if (auto md_handle = chatConstructor.RegisterStruct<ChatMessage>())
    {
        md_handle.RegisterMember("sender", &ChatMessage::sender);
        md_handle.RegisterMember("message", &ChatMessage::message);
        md_handle.RegisterMember("target", &ChatMessage::target);
        md_handle.RegisterMember("timestampText", &ChatMessage::timestampText);
    }

    chatConstructor.RegisterArray<std::vector<ChatMessage>>();
    chatConstructor.Bind("messages", &chatData.messages);
    chatConstructor.Bind("chat_input_text", &chatInputText);
    chatConstructor.Bind("curr_msg_target", &chatData.currMsgTarget);
    chatConstructor.BindEventCallback(
        "chat_send_msg", &UserInterface::onChatSendMsg, this);
    chatConstructor.BindEventCallback(
        "chat_scroll", &UserInterface::onChatScroll, this);
    chatConstructor.BindEventCallback(
        "chat_scroll_down", &UserInterface::onChatScrollDown, this);
    chatConstructor.BindEventCallback(
        "chat_sender_click", &UserInterface::onChatSenderClick, this);
    rmlModelChat = chatConstructor.GetModelHandle();
}

void UserInterface::onChatSendMsg(Rml::DataModelHandle handle,
                                  Rml::Event& event,
                                  const Rml::VariantList& args)
{
    (void)handle;
    (void)event;
    (void)args;
    LG_D("Chat send message");
    submitChatInput();
}

void UserInterface::onChatScroll(Rml::DataModelHandle handle,
                                 Rml::Event& event,
                                 const Rml::VariantList& args)
{
    (void)handle;
    (void)args;
    Rml::Element* const target = event.GetTargetElement();
    if (!target)
    {
        return;
    }
    enableScrollDown = isChatScrollNearBottom(target);
}

bool UserInterface::isChatScrollNearBottom(Rml::Element* scrollElement) const
{
    static constexpr float kThresholdPx = 48.f;
    if (!scrollElement)
    {
        return true;
    }
    const float scrollTop = scrollElement->GetScrollTop();
    const float scrollHeight = scrollElement->GetScrollHeight();
    const float clientHeight = scrollElement->GetClientHeight();
    const float maxScroll = scrollHeight - clientHeight;
    if (maxScroll <= 0.f)
    {
        return true;
    }
    return (maxScroll - scrollTop) <= kThresholdPx;
}

void UserInterface::onChatScrollDown(Rml::DataModelHandle handle,
                                     Rml::Event& event,
                                     const Rml::VariantList& args)
{
    (void)handle;
    (void)event;
    (void)args;
    enableScrollDown = true;
    scrollChatOnNextUpdate = true;
}

void UserInterface::onChatSenderClick(Rml::DataModelHandle handle,
                                      Rml::Event& event,
                                      const Rml::VariantList& args)
{
    (void)event;
    if (args.empty())
    {
        return;
    }
    const std::string sender = args[0].Get<std::string>();
    if (sender.empty())
    {
        return;
    }
    if (chatData.currMsgTarget != sender)
    {
        chatData.currMsgTarget = sender;
        handle.DirtyVariable("curr_msg_target");
        resetCmdHistoryBrowse();
    }
}

void UserInterface::submitChatInput()
{
    if (chatInputText.empty())
    {
        return;
    }
    InputMsgParseData parseData;
    if (!parseSendMsg(chatInputText, parseData))
    {
        return;
    }
    if (parseData.target != chatData.currMsgTarget)
    {
        chatData.currMsgTarget = parseData.target;
        rmlModelChat.DirtyVariable("curr_msg_target");
    }
    if (parseData.target == "cmd")
    {
        pushCmdHistory(parseData.message);
    }
    resetCmdHistoryBrowse();
    chatData.addMessage(
        {"me", parseData.message, parseData.target, tim::getCurrentTimeU()});
    chatInputText.clear();
    rmlModelChat.DirtyVariable("messages");
    rmlModelChat.DirtyVariable("chat_input_text");
    scrollChatOnNextUpdate = true;
}

void UserInterface::focusChatInput()
{
    if (!rmlContext || !chatOpen)
    {
        return;
    }
    const UiDocHandle chatDoc = rmlDocLib.getHandle("chat");
    if (!chatDoc.isValid())
    {
        return;
    }
    auto docPtr = rmlDocLib.getItem(chatDoc);
    if (!docPtr || !*docPtr)
    {
        return;
    }
    if (Rml::Element* input = (*docPtr)->GetElementById("chat-input"))
    {
        input->Focus();
    }
}

bool UserInterface::parseSendMsg(const string& message,
                                 InputMsgParseData& parseData)
{
    string remaining;
    if (message.empty())
    {
        return false;
    }
    if (message[0] == '/')
    {
        size_t spacePos = message.find(' ');
        string target = message.substr(1, spacePos - 1);
        if (target.empty())
        {
            LG_W("Invalid empty chat target");
            return false;
        }
        // Check if new target valid?
        parseData.target = target;
        remaining = message.substr(spacePos + 1);
        LG_D("Set new chat target: {}", target);
    }
    else
    {
        parseData.target = chatData.currMsgTarget;
        remaining = message;
    }
    if (parseData.target == "cmd")
    {
        LG_D("Command: {}", message);
        parseData.message = remaining;
        // todo: fix commands
        // cmdCallback(parseData.message);
        return true;
    }
    else
    {
        parseData.message = remaining;
    }
    return true;
}

bool UserInterface::isChatInputFocused() const
{
    if (!rmlContext || !chatOpen)
    {
        return false;
    }
    Rml::Element* el = rmlContext->GetFocusElement();
    while (el)
    {
        if (el->GetId() == "chat-input")
        {
            return true;
        }
        el = el->GetParentNode();
    }
    return false;
}

void UserInterface::resetCmdHistoryBrowse()
{
    cmdHistoryBrowseIndex = -1;
    cmdHistoryDraft.clear();
}

void UserInterface::pushCmdHistory(const std::string& cmd)
{
    if (maxCmdHistoryEntries == 0 || cmd.empty())
    {
        return;
    }
    if (!cmdHistory.empty() && cmdHistory.back() == cmd)
    {
        return;
    }
    cmdHistory.push_back(cmd);
    while (cmdHistory.size() > maxCmdHistoryEntries)
    {
        cmdHistory.erase(cmdHistory.begin());
    }
}

bool UserInterface::handleCmdHistoryKey(Rml::Input::KeyIdentifier key)
{
    if (cmdHistory.empty() || maxCmdHistoryEntries == 0)
    {
        return false;
    }
    if (key == Rml::Input::KI_UP)
    {
        if (cmdHistoryBrowseIndex < 0)
        {
            cmdHistoryDraft = chatInputText;
            cmdHistoryBrowseIndex = static_cast<int>(cmdHistory.size()) - 1;
        }
        else if (cmdHistoryBrowseIndex > 0)
        {
            cmdHistoryBrowseIndex--;
        }
        else
        {
            return true;
        }
        chatInputText = cmdHistory[static_cast<size_t>(cmdHistoryBrowseIndex)];
        rmlModelChat.DirtyVariable("chat_input_text");
        return true;
    }
    if (key == Rml::Input::KI_DOWN)
    {
        if (cmdHistoryBrowseIndex < 0)
        {
            return false;
        }
        if (cmdHistoryBrowseIndex < static_cast<int>(cmdHistory.size()) - 1)
        {
            cmdHistoryBrowseIndex++;
            chatInputText =
                cmdHistory[static_cast<size_t>(cmdHistoryBrowseIndex)];
        }
        else
        {
            cmdHistoryBrowseIndex = -1;
            chatInputText = cmdHistoryDraft;
        }
        rmlModelChat.DirtyVariable("chat_input_text");
        return true;
    }
    return false;
}

}  // namespace ui

template class con::ItemLib<Rml::ElementDocument*>;