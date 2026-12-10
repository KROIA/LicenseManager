#include "AppSettingsImpl.h"

AppSettingsImpl& AppSettingsImpl::instance()
{
	static AppSettingsImpl settings;
	static bool loaded = false;
	if (!loaded)
	{
		settings.AppSettings::ApplicationSettings::load();
		loaded = true;
	}
	return settings;
}

void Preferences::load()
{
	if (!persistent)
		return;
	auto& w = AppSettingsImpl::getWindowGroup();
	recent = w.recentProjects.getValue().toString().split('\n', Qt::KeepEmptyParts);
	recent.removeAll(QString());
	dark = w.darkTheme.getValue().toBool();
	lastFolder = w.lastFolder.getValue().toString();
	scriptsRoot = w.scriptsRoot.getValue().toString();   // an old setting is the override
	installToolsAllowed = w.installToolsAllowed.getValue().toBool();
}

void Preferences::save() const
{
	if (!persistent)
		return;
	auto& w = AppSettingsImpl::getWindowGroup();
	w.recentProjects = recent.join('\n');
	w.darkTheme = dark;
	w.lastFolder = lastFolder;
	w.scriptsRoot = scriptsRoot;
	w.installToolsAllowed = installToolsAllowed;
	AppSettingsImpl::save();
}
