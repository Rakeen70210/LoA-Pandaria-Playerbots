#include "ModuleContent.h"
#include "BuiltInConfig.h"
#include "Config.h"
#include "CryptoHash.h"
#include "DatabaseEnv.h"
#include "DBUpdater.h"
#include "Log.h"
#include "Util.h"
#include <boost/filesystem/operations.hpp>
#include <boost/filesystem/path.hpp>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace fs = boost::filesystem;

bool ModuleConfig::Load(std::string const& module)
{
    static std::set<std::string> loaded;
    if (loaded.count(module))
        return true;

    fs::path dir = fs::path(sConfigMgr->GetFilename()).parent_path();
    std::string file = (dir / (module + ".conf")).generic_string();
    if (!fs::exists(file))
        file += ".dist";

    if (!fs::exists(file))
    {
        TC_LOG_WARN("server.loading", "%s: no %s.conf next to worldserver.conf, using defaults", module.c_str(), module.c_str());
        loaded.insert(module);
        return false;
    }

    std::string error;
    if (!sConfigMgr->LoadAdditionalFile(file, true, error))
    {
        TC_LOG_ERROR("server.loading", "%s: cannot read %s: %s", module.c_str(), file.c_str(), error.c_str());
        return false;
    }

    TC_LOG_INFO("server.loading", "%s: loaded %s", module.c_str(), file.c_str());
    loaded.insert(module);
    return true;
}

namespace
{
    std::vector<ModuleContentFeature>& Features()
    {
        static std::vector<ModuleContentFeature> features;
        return features;
    }

    std::vector<ModuleContentStatus>& Status()
    {
        static std::vector<ModuleContentStatus> status;
        return status;
    }

    bool ReadFile(std::string const& path, std::string& out)
    {
        std::ifstream in(path, std::ios::binary);
        if (!in.is_open())
            return false;
        std::ostringstream ss;
        ss << in.rdbuf();
        out = ss.str();
        return true;
    }
}

void ModuleContent::Register(ModuleContentFeature feature)
{
    Features().push_back(std::move(feature));
}

std::vector<ModuleContentStatus> const& ModuleContent::GetStatus()
{
    return Status();
}

void ModuleContent::Apply()
{
    std::vector<ModuleContentFeature> const& features = Features();
    if (features.empty())
        return;

    TC_LOG_INFO("server.loading", "Applying module database content...");

    WorldDatabase.DirectExecute(
        "CREATE TABLE IF NOT EXISTS `module_content` ("
        "`module` VARCHAR(64) NOT NULL, "
        "`feature` VARCHAR(64) NOT NULL, "
        "`installed` TINYINT UNSIGNED NOT NULL DEFAULT 0 COMMENT '1 = install.sql, 0 = uninstall.sql applied last', "
        "`hash` CHAR(40) NOT NULL DEFAULT '' COMMENT 'sha1 of the applied file', "
        "`applied_at` TIMESTAMP NOT NULL DEFAULT CURRENT_TIMESTAMP ON UPDATE CURRENT_TIMESTAMP, "
        "PRIMARY KEY (`module`, `feature`)"
        ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COMMENT='toggleable module content (ModuleContent.cpp)'");

    std::map<std::pair<std::string, std::string>, std::pair<bool, std::string>> applied;
    if (QueryResult result = WorldDatabase.Query("SELECT `module`, `feature`, `installed`, `hash` FROM `module_content`"))
    {
        do
        {
            Field* fields = result->Fetch();
            applied[{ fields[0].GetString(), fields[1].GetString() }] = { fields[2].GetUInt8() != 0, fields[3].GetString() };
        } while (result->NextRow());
    }

    std::string const sourceDir = BuiltInConfig::GetSourceDirectory();
    uint32 changed = 0, failed = 0;
    std::set<std::string> moduleChanged;   // a feature of this module was (re)applied: re-apply the ones after it too
    Status().clear();

    for (ModuleContentFeature const& feature : features)
    {
        ModuleConfig::Load(feature.Module);

        bool enabled = true;
        for (std::string const& key : feature.Keys)
            enabled = enabled && sConfigMgr->GetBoolDefault(key, feature.Default);

        char const* dbName = feature.Database == ModuleContentDatabase::World ? "world" : "characters";
        std::string const file = (fs::path(sourceDir) / "modules" / feature.Module / "data" / "sql" / dbName / feature.Name
            / (enabled ? "install.sql" : "uninstall.sql")).generic_string();

        std::string content;
        if (!ReadFile(file, content))
        {
            TC_LOG_ERROR("server.loading", "%s/%s: missing %s (set SourceDirectory in worldserver.conf to the source tree)",
                feature.Module.c_str(), feature.Name.c_str(), file.c_str());
            Status().push_back({ &feature, enabled, false });
            ++failed;
            continue;
        }

        std::string const hash = ByteArrayToHexStr(Trinity::Crypto::SHA1::GetDigestOf(content));
        auto itr = applied.find({ feature.Module, feature.Name });
        if (itr != applied.end() && itr->second.first == enabled && itr->second.second == hash
            && !moduleChanged.count(feature.Module))
        {
            Status().push_back({ &feature, enabled, true });
            continue;
        }

        bool ok = feature.Database == ModuleContentDatabase::World
            ? DBUpdater<WorldDatabaseConnection>::ApplyFileChecked(WorldDatabase, file)
            : DBUpdater<CharacterDatabaseConnection>::ApplyFileChecked(CharacterDatabase, file);

        if (!ok)
        {
            TC_LOG_ERROR("server.loading", "%s/%s: applying %s failed, the content stays as it was",
                feature.Module.c_str(), feature.Name.c_str(), file.c_str());
            Status().push_back({ &feature, enabled, false });
            ++failed;
            continue;
        }

        moduleChanged.insert(feature.Module);
        WorldDatabase.DirectPExecute("REPLACE INTO `module_content` (`module`, `feature`, `installed`, `hash`) VALUES ('%s', '%s', %u, '%s')",
            feature.Module.c_str(), feature.Name.c_str(), enabled ? 1 : 0, hash.c_str());
        TC_LOG_INFO("server.loading", "%s/%s: %s", feature.Module.c_str(), feature.Name.c_str(), enabled ? "installed" : "removed");
        Status().push_back({ &feature, enabled, true });
        ++changed;
    }

    TC_LOG_INFO("server.loading", ">> Module content: %u features, %u changed, %u failed", uint32(features.size()), changed, failed);
}
