# Sestavení IN-12 2.0.2

[Zpět na úvod](../README.md) · [První přechod ze SV1.2](upgrade-sv12.md)

Zdrojový tag `source-v2.0.2` a příloha **IN12-Source-2.0.2.zip** obsahují aplikaci ESP8266, web, zkušební zavaděč, Windows updater, průvodce, převodník a testy. Jde o výběr bez vývojové historie, místních záloh a původního firmware SV1.2. Starší automatický archiv GitHubu pro tag `v2.0.2` vznikl ještě před přidáním zdrojových souborů.

## Výběr verze

Příkazy a otisk níže platí pro zdrojový ZIP nebo tag `source-v2.0.2`. Větev main obsahuje vývojovou 2.0.3. Pro ni je referenční výsledek 448 512 B, SHA-256 `382104874800f7a2d9035fa532d6b321c21f0792f2533a5838516666bced6410`. Nástroje pro Windows ve větvi main ověřují tento vývojový otisk.

## Běžný firmware

Referenční sestavení vzniklo ve Windows s PlatformIO Core 6.2.0.post1 (Python 3.11.7), platformou espressif8266 4.2.1 a Arduino Core 3.1.2. Z kořene projektu spusťte v PowerShellu 7 následující příkazy. Pokud není pio na PATH, použijte `& "$HOME/.platformio/penv/Scripts/pio.exe"` místo `pio`.

```powershell
pio run -e in12-lab
py -B -X utf8 tools/check_build.py in12-lab
Get-FileHash .pio/build/in12-lab/firmware.bin -Algorithm SHA256
```

Očekávaná velikost je **448 576 B** a SHA-256 `c6f8189fa4cb5d2696d35664d92405148c157fc1771729606eddbc27a1fcaa2a`. Kontrola zahrnuje profil, IRAM a shodu čtyř vložených webových stránek. Ponechte konce řádků podle .gitattributes. Stránky settings.html a about.html používají ve vydání CRLF. Jiná verze komprese nebo převod řádků může změnit výsledný otisk. Při neshodě nepoužívejte vlastní obraz jako ověřené vydání.

Není potřeba vytvářet soubor s hesly. Historický tools/rescue_keys.py se při tomto sestavení nepoužívá. Přístupové údaje generují až hodiny. Další profily v platformio.ini slouží pro zkoušky. `in12-trial` je mezivýsledek pro sestavení přechodového balíku.

## Windows a testy

Pro zdrojovou verzi IN12-Update.exe je potřeba .NET Framework 4.8 s kompilátorem csc.exe. Program je svázaný s otiskem vydaného BIN. Změněný BIN odmítne. Pro nativní testy je potřeba platformio/toolchain-gccmingw32 1.50100.0 podle [přípravy přechodu](upgrade-sv12.md).

```powershell
./tools/build_updater.ps1
./test.ps1
py -B -X utf8 -m unittest discover -s tests
py -B tests/updater_mock.py
```

Test aplikace používá místní HTTP simulátor. Webové testy vyžadují navíc Node.js, Playwright a Chrome. Po sestavení firmwaru a nativních testů lze spustit například `node tests/web_firmware.cjs`. Žádný z uvedených testů nenahrává firmware do hodin.

Licenční informace knihoven, jejich zdroje a objektové soubory pro opětovné sestavení jsou v příloze [IN12-Relink-2.0.2.zip](https://github.com/MartinDejmal/in12-releases/releases/download/v2.0.2/IN12-Relink-2.0.2.zip).
