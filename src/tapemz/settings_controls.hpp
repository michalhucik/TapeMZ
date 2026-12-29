/**
 * @file settings_controls.hpp
 * @brief Společné prvky oddílů dialogu nastavení. Všechny volá hlavní vlákno uvnitř okna dialogu.
 */
#pragma once

/** @brief Začne řádek s popiskem ve společném sloupci, následující pole dostane zbytek šířky.
 * @param label Přeložený popisek, pouze vypůjčený.
 * @post Na úzké ploše zůstane pole pod popiskem. */
void settingsRow(const char *label);

/** @brief Vrátí odsazení voleb bez popisku, aby začínaly pod poli.
 * @return Odsazení v pixelech, na úzké ploše nula. */
float settingsIndent();

/** @brief Nakreslí zaškrtávací pole, popisek zalomí na hranicích slov nebo znaků podle aktivního písma.
 * @param label Platný vypůjčený popisek UTF-8 bez oddělovače ID.
 * @param[in,out] value Hodnota v pracovní kopii nastavení, změní se při aktivaci.
 * @param hint Rezervovat místo pro nápovědu volanou hned po tomto prvku.
 * @post Obnoví styl okolního formuláře. Aktivní je celý popisek včetně dalších řádků. Identita nezávisí na šířce okna.
 * @throws std::bad_alloc Při nedostatku paměti na zalomený popisek. */
void settingsOption(const char *label,bool &value,bool hint=false);

/** @brief Nakreslí pole výběru ze seznamu ve stylu mzdisku, šířku nastavuje volající.
 * @param id Nezobrazený jedinečný identifikátor ImGui.
 * @param names Platné názvy položek UTF-8, zapůjčené do návratu.
 * @param count Počet názvů, v režimu jazyků ve stejném pořadí jako Preferences::languages.
 * @param selected Index platné výchozí položky.
 * @param languages Kreslit značky jazyků včetně rozlišení volby podle systému a zpřístupnit cíle zkoušce.
 * @return Index po případné volbě. Zavření bez výběru ponechá původní hodnotu. */
int settingsChoice(const char *id,const char *const *names,int count,int selected,bool languages=false);

/** @brief Oddělí skupinu voleb menším titulkem a linkou ve zbývající šířce.
 * @param label Platný vypůjčený popisek UTF-8 bez oddělovače ID.
 * @post Spotřebuje výšku řádku, nezasahuje do nastavení okolních prvků. */
void settingsSection(const char *label);
