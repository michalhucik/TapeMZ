"""Ověří úplnost překladů TapeMZ! a zachování parametrů ve všech sestavených katalozích."""
import ast
import gettext
import re
from pathlib import Path
import sys


def required_messages(template):
    """Načte povinné zprávy a oddělí formátovací parametry od běžných procent."""
    result = set()
    formats = set()
    for block in template.read_text(encoding="utf-8").split("\n\n"):
        if "#: " not in block:
            continue
        key = block.split("\nmsgid ", 1)[1].split("\nmsgstr ", 1)[0]
        msgid = ast.literal_eval("(" + key + ")")
        result.add(msgid)
        if re.search(r"^#, .*(?<!-)\bc-format\b", block, re.M):
            formats.add(msgid)
    if not {"Analyze selection", "Z80 disassembly", "BASIC listing (1Z-016)", "Settings", "Select folder", "Bookmarks", "Add marker", "Preview export", "Stop and open WAV",
            "Pause / Stop the Tape", "MZ File", "Snapshot (legacy)"} <= result:
        raise ValueError("Missing shared UI source references")
    return result, formats


def main():
    """Porovná reálné MO, aby prázdné a neověřené překlady neprošly jako hotové."""
    required, formats = required_messages(Path(sys.argv[1]))
    # Seznam chrání i proti nechtěnému vynechání důležitých prvků při extrakci.
    required.update(Path(__file__).with_name("common-ui.txt").read_text(encoding="utf-8").splitlines())
    catalogs = {}
    for po in sorted(Path("src/locale").glob("*/LC_MESSAGES/tapemz.po")):
        lang = po.parents[1].name
        with (Path("locale") / lang / "LC_MESSAGES/tapemz.mo").open("rb") as stream:
            translations = gettext.GNUTranslations(stream)
        # Shodné překlady (například jednotky KiB) odlišujeme od anglické náhrady.
        catalogs[lang] = set(translations._catalog) - {""}
        # Pořadí i přesnost argumentů sdílených hlášení kontrolujeme také po překladu do MO.
        for key in required & catalogs[lang]:
            pattern = r"%[-+ #0]*[0-9]*(?:[.][0-9]+)?(?:ll|l|z)?[udiXxsf%]"
            # Značky vzoru jména i zápis neznámých bajtů jsou doslovné i v překladech.
            value = translations.gettext(key)
            if sorted(re.findall(r"{\w+}", key)) != sorted(re.findall(r"{\w+}", value)):
                raise ValueError(f"{lang}: changed placeholders in {key!r}")
            if (key.startswith(" "), key.endswith(" ")) != (value.startswith(" "), value.endswith(" ")):
                raise ValueError(f"{lang}: changed separator in {key!r}")
            if key not in formats:
                pattern = r"(\d+)\s*%"
                if re.findall(pattern, key) != re.findall(pattern, value):
                    raise ValueError(f"{lang}: changed percentages in {key!r}")
            elif re.findall(pattern, key) != re.findall(pattern, value):
                raise ValueError(f"{lang}: changed format in {key!r}")
    missing_languages = set("cs de es fr it ja nl pl sk uk".split()) - catalogs.keys()
    if missing_languages:
        raise ValueError(f"Missing language catalogs: {sorted(missing_languages)}")
    failed = False
    for lang, messages in catalogs.items():
        obsolete = messages - required
        if obsolete:
            print(f"{lang}: obsolete translations: {sorted(obsolete)}", file=sys.stderr)
            failed = True
        missing = required - messages
        if missing:
            print(f"{lang}: missing translations: {sorted(missing)}", file=sys.stderr)
            failed = True
    if failed:
        sys.exit(1)
    print(f"Shared UI translations: {len(required)} messages in {len(catalogs)} catalogs")


if __name__ == "__main__":
    main()
