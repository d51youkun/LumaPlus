#ifndef CTRPLUGINFRAMEWORKIMPL_PLUGINMENUTOOLS_HPP
#define CTRPLUGINFRAMEWORKIMPL_PLUGINMENUTOOLS_HPP

#include "CTRPluginFrameworkImpl/Config.hpp"
#include "CTRPluginFrameworkImpl/Graphics.hpp"
#include "CTRPluginFrameworkImpl/System.hpp"
#include "CTRPluginFrameworkImpl/Menu/Menu.hpp"
#include "CTRPluginFrameworkImpl/Menu/MenuFolderImpl.hpp"
#include "CTRPluginFrameworkImpl/Menu/MenuEntryImpl.hpp"
#include "CTRPluginFrameworkImpl/Menu/MenuItem.hpp"

#include "CTRPluginFrameworkImpl/Menu/HexEditor.hpp"
#include "CTRPluginFrameworkImpl/Menu/GatewayRAMDumper.hpp"

#include <vector>
#include <string>
#include "MenuEntryTools.hpp"

namespace CTRPluginFramework
{
    class PluginMenuTools
    {
        using EventList = std::vector<Event>;
    public:
    #if CTRPF_FEATURE_HEX_EDITOR
        PluginMenuTools(std::string &about, HexEditor &hexEditor);
    #else
        PluginMenuTools(std::string &about);
    #endif
        void UpdateSettings();
        void InitMenu();
        ~PluginMenuTools(){}

        // Return true if the Close Button is pressed, else false
        bool    operator()(EventList &eventList, Time &delta);
        void    TriggerHexEditor(bool isEnabled) const;
    private:

        void    _ProcessEvent(Event &event);
        void    _RenderTop(void);
        void    _RenderTopMenu(void);
        void    _RenderBottom(void);
        void    _Update(Time delta);

        std::string     _about;
        MenuFolderImpl  _mainMenu;
    #if CTRPF_FEATURE_TOOLS_MISC
        MenuFolderImpl  _miscellaneousMenu;
    #endif
    #if CTRPF_FEATURE_SCREENSHOTS
        MenuFolderImpl  _screenshotMenu;
    #endif
    #if CTRPF_FEATURE_TOOLS_SETTINGS
        MenuFolderImpl  _settingsMenu;
    #endif
    #if CTRPF_FEATURE_HEX_EDITOR
        MenuEntryTools  *_hexEditorEntry;
        HexEditor       &_hexEditor;
    #endif
    #if CTRPF_FEATURE_RAM_DUMPER
        GatewayRAMDumper    _gatewayRamDumper;
    #endif
        Menu            _menu;
        TextBox         _abouttb;
        bool            _exit;
    };
}

#endif