#pragma once

#include <AppSettings.h>
#include <QStringList>

// The tool's own settings: paths and UI choices only (never project content, keys or passwords).
class AppSettingsImpl : public AppSettings::ApplicationSettings
{
public:
	AppSettingsImpl()
		: ApplicationSettings("LicenseManagerToolSettings")
	{
		setPath("data");
		addGroup(window);
	}

	class Window : public AppSettings::SettingsGroup
	{
	public:
		Window()
			: SettingsGroup("Window")
		{
			addSetting(recentProjects);
			addSetting(darkTheme);
			addSetting(lastFolder);
			addSetting(scriptsRoot);
			addSetting(installToolsAllowed);
		}

		AppSettings::Setting recentProjects = AppSettings::Setting("recentProjects", "");   // paths, one per line
		AppSettings::Setting darkTheme = AppSettings::Setting("darkTheme", false);
		AppSettings::Setting lastFolder = AppSettings::Setting("lastFolder", "");
		AppSettings::Setting scriptsRoot = AppSettings::Setting("scriptsRoot", "");   // advanced override: a confirmed folder server/cloudflare ("" = the embedded scripts)
		AppSettings::Setting installToolsAllowed = AppSettings::Setting("installToolsAllowed", false);   // the user agreed to npm ci
	};

	static AppSettingsImpl& instance();
	static Window& getWindowGroup() { return instance().window; }
	static void save() { instance().AppSettings::ApplicationSettings::save(); }

private:
	Window window;
};

// What the window remembers. In memory; load() / save() touch the settings file only when
// persistent (the --screenshots switch must not read or write the user's settings).
struct Preferences
{
	QStringList recent;
	bool dark = false;
	QString lastFolder;
	QString scriptsRoot;   // advanced override, confirmed by the user: run the Node scripts from this folder instead of the embedded ones
	bool installToolsAllowed = false;   // the user agreed to download the Cloudflare tools (wrangler) with npm
	bool persistent = true;

	void load();
	void save() const;
};
