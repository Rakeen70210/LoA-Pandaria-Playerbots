/*
 * AzerothCore-style module support for the modules/ folder:
 *
 *  - ModuleConfig::Load("mod_x") reads mod_x.conf (or mod_x.conf.dist) next to worldserver.conf. `.reload config`
 *    re-reads it.
 *  - Toggleable database content. A module registers "features"; each one is a folder
 *        modules/<module>/data/sql/<world|characters>/<feature>/install.sql + uninstall.sql
 *    switched by one or more boolean config keys (all of them must be on). At startup, before any world table is
 *    loaded, install.sql is applied for every enabled feature and uninstall.sql for every disabled one, whenever the
 *    switch or the file changed since the last start (state in world.module_content). Both files must be idempotent.
 *    Features are applied in registration order; once one is (re)applied, the later features of the same module are
 *    re-applied too, so a later feature may build on rows an earlier one recreates.
 *    Changing a content switch therefore needs a restart; behaviour switches in the modules apply on .reload config.
 *
 * Register features from the module's main .cpp (the file with AddSC_<module>, so the linker keeps it):
 *
 *     static ModuleContentRegistrar const content({
 *         { "mod_x", "Npcs", { "ModX.Enable", "ModX.Npcs" } },
 *     });
 */

#ifndef TRINITY_MODULE_CONTENT_H
#define TRINITY_MODULE_CONTENT_H

#include "Define.h"
#include <initializer_list>
#include <string>
#include <vector>

namespace ModuleConfig
{
    // Loads <module>.conf next to worldserver.conf, else <module>.conf.dist; once per module. False if neither exists.
    TC_GAME_API bool Load(std::string const& module);
}

enum class ModuleContentDatabase : uint8
{
    World,
    Characters
};

struct ModuleContentFeature
{
    std::string Module;                 // folder under modules/, also the name of its .conf
    std::string Name;                   // folder under data/sql/<database>/
    std::vector<std::string> Keys;      // config switches; the feature is installed only while all are on
    bool Default = true;                // value of a missing key
    ModuleContentDatabase Database = ModuleContentDatabase::World;
};

struct ModuleContentStatus
{
    ModuleContentFeature const* Feature;
    bool Enabled;                       // what the config asked for at startup
    bool Applied;                       // the matching sql file is in the database
};

class TC_GAME_API ModuleContent
{
public:
    static void Register(ModuleContentFeature feature);

    // Installs / removes every registered feature to match its switches. Called once from World::SetInitialWorldSettings.
    static void Apply();

    static std::vector<ModuleContentStatus> const& GetStatus();
};

struct ModuleContentRegistrar
{
    ModuleContentRegistrar(std::initializer_list<ModuleContentFeature> features)
    {
        for (ModuleContentFeature const& feature : features)
            ModuleContent::Register(feature);
    }
};

#endif
