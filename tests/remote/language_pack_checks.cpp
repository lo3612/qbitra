// SPDX-License-Identifier: GPL-3.0-or-later

#include "remote/appearance.h"
#include "remote/connection.h"
#include "remote/localization.h"
#include "remote/optionsdialog.h"
#include <QApplication>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>

using namespace Qt::Literals::StringLiterals;
using Remote::Localization;

void check(bool ok, const char *message)
{
    if (!ok)
        qFatal("%s", message);
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    Localization localization(app);
    using Language = Localization::Language;
    const auto translated = [] { return QCoreApplication::translate("PackProbe", "Client"); };
    const auto qtTranslated = [] { return QCoreApplication::translate("PackProbe", "Qt base"); };
    const auto installed = Localization::installedLanguageKeys();
    check(installed.contains(u"fr"_s) && installed.contains(u"fr_CA"_s) && installed.contains(u"fr-FR"_s)
        && installed.contains(u"zh_Hant"_s) && installed.contains(u"sr_Latn_RS"_s)
        && !installed.contains(u"de_DE"_s) && !installed.contains(u"en"_s)
        && !installed.contains(u"zh_CN"_s), "Installed list rejected valid packs or included corrupt/reserved packs");
    qInfo("PASS installed catalog scan");
    check(Localization::languageFromKey(u"fr") == Language::System
        && Localization::languageFromKey(u"en") == Language::English
        && Localization::languageFromKey(u"zh_CN") == Language::SimplifiedChinese
        && Localization::resolveLanguage(Language::System, QLocale(u"zh_SG"_s)) == Language::SimplifiedChinese
        && Localization::resolveLanguage(Language::System, QLocale(u"zh_TW"_s)) == Language::English
        && localization.install(Language::SimplifiedChinese)
        && localization.effectiveLanguage() == Language::SimplifiedChinese
        && localization.install(Language::English) && (translated() == u"Client"), "Legacy enum or embedded catalog regression");
    qInfo("PASS legacy enum and embedded catalogs");
    check(localization.installSavedLanguage(u"fr-FR") && (translated() == u"French France")
        && (qtTranslated() == u"French Qt")
        && (localization.effectiveLanguageKey() == u"fr-FR"), "Exact saved pack or optional Qt base did not load");
    check(!localization.installSavedLanguage(u"de_DE") && (translated() == u"French France")
        && !localization.installSavedLanguage(u"pt_PT") && (localization.effectiveLanguageKey() == u"fr-FR"),
        "Invalid saved pack changed the installed translators");
    check(localization.installSavedLanguage(u"fr") && (translated() == u"French generic") && (qtTranslated() == u"Qt base"),
        "Pack failed without an optional Qt base catalog");
    qInfo("PASS exact external load, optional Qt base, and invalid pack retention");
    check(localization.installSavedLanguage(u"system", QLocale(u"fr_CA"_s)) && (translated() == u"French Canada"),
        "System did not prefer exact fr_CA");
    check(localization.installSavedLanguage(u"system", QLocale(u"fr_BE"_s)) && (translated() == u"French generic"),
        "System did not prefer the generic catalog over another region");
    check(localization.installSavedLanguage(u"system", QLocale(u"de_DE"_s)) && (translated() == u"German generic"),
        "System did not skip the corrupt exact match");
    check(localization.installSavedLanguage(u"system", QLocale(u"zh_TW"_s)) && (translated() == u"Traditional Han"),
        "System did not match Traditional Han");
    check(localization.installSavedLanguage(u"system", QLocale(u"zh_CN"_s))
        && localization.effectiveLanguage() == Language::SimplifiedChinese, "System did not preserve shipped Simplified Chinese");
    check(localization.installSavedLanguage(u"system", QLocale(u"sr_Latn_RS"_s)) && (translated() == u"Serbian Latin"),
        "System did not distinguish the Latin and Cyrillic scripts");
    check(localization.installSavedLanguage(u"system", QLocale(u"ja_JP"_s)) && (localization.effectiveLanguage() == Language::English),
        "System did not fall back to built-in English");
    qInfo("PASS System locale, territory, script, corrupt match fallback and built-in fallback");
    QTemporaryDir data;
    check(data.isValid(), "Could not create temporary settings");
    QSettings settings(data.filePath(u"settings.ini"_s), QSettings::IniFormat);
    settings.setValue(u"GUI/Language"_s, u"fr-FR"_s);
    Remote::initializeAppearance(&settings);
    Remote::Connection connection;
    {
        Remote::OptionsDialog options(&connection, nullptr, &settings);
        QSignalSpy restart(&options, &Remote::OptionsDialog::interfaceLanguageChanged);
        auto *combo = options.findChild<QComboBox *>(u"comboLanguage"_s);
        auto *buttons = options.findChild<QDialogButtonBox *>(u"buttonBox"_s);
        check(combo && buttons && (combo->currentData() == u"fr-FR"_s), "Settings could not round-trip the external code");
        combo->setCurrentIndex(combo->findData(u"fr_CA"_s));
        auto *apply = buttons->button(QDialogButtonBox::Apply);
        check(apply && apply->isEnabled(), "Apply was unavailable after selecting the external pack");
        apply->click();
        check((restart.count() == 1) && (settings.value(u"GUI/Language"_s) == u"fr_CA"_s)
            && localization.effectiveLanguage() == Language::English, "External pack save or restart-request signal failed");
    }
    settings.setValue(u"GUI/Language"_s, u"de_DE"_s);
    Remote::OptionsDialog missing(&connection, nullptr, &settings);
    auto *combo = missing.findChild<QComboBox *>(u"comboLanguage"_s);
    check(combo && (combo->currentData() == u"de_DE"_s) && combo->currentText().contains(u"unavailable"_s),
        "Unavailable saved selection did not survive opening Options");
    qInfo("PASS external Options round-trip and restart request");
    return 0;
}
