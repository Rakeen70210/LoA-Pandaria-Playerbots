/*
* This file is part of the Legends of Azeroth Pandaria Project. See THANKS file for Copyright information
*
* This program is free software; you can redistribute it and/or modify it
* under the terms of the GNU General Public License as published by the
* Free Software Foundation; either version 2 of the License, or (at your
* option) any later version.
*
* This program is distributed in the hope that it will be useful, but WITHOUT
* ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or
* FITNESS FOR A PARTICULAR PURPOSE. See the GNU General Public License for
* more details.
*
* You should have received a copy of the GNU General Public License along
* with this program. If not, see <http://www.gnu.org/licenses/>.
*/
#include "Define.h"
#include <vector>
#include <string>

// Includes list
void AddSC_mod_creature_damage();
void AddSC_mod_discovery_caches();
void AddSC_mod_exemple();
void AddSC_mod_fishing_junk();
void AddSC_mod_lost_elites();
void AddSC_mod_playerbots();
void AddSC_mod_restored_sources();
void AddSC_mod_tiered_progression();


#include "ModulesLoader.h"

/// Exposed in script modules to register all scripts to the ScriptMgr.
void AddModulesScripts()
{
    // Modules
        AddSC_mod_creature_damage();
    AddSC_mod_discovery_caches();
    AddSC_mod_exemple();
    AddSC_mod_fishing_junk();
    AddSC_mod_lost_elites();
    AddSC_mod_playerbots();
    AddSC_mod_restored_sources();
    AddSC_mod_tiered_progression();

}
