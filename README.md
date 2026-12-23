# Digitronové hodiny IN-12 · firmware pro HV1.0

[Předběžné vydání 2.0.2](https://github.com/MartinDejmal/in12-releases/releases/tag/v2.0.2) · [Český manuál](https://github.com/MartinDejmal/in12-releases/releases/download/v2.0.2/IN12-Manual-CS-2.0.2.pdf)

Pro čtyřmístné hodiny IN-12 HV1.0 s ESP8266, 4 MiB flash, základním profilem 4M1M a místní aktualizací řady 2.0. Navazuje na původní hodiny RetroModding. Na jednom kusu HV1.0 byl 23. 12. 2026 přes veřejný průvodce pro Windows ověřen přechod ze standardní 2.0.1 na 2.0.2. Po aktualizaci i po dalším restartu odpovídal otisk běžícího obrazu vydanému BIN. Obě úložiště se načetla z flash a čas se synchronizoval přes NTP. Po restartu se znovu exportované heslo i klíč shodovaly s první zálohou. Přihlášení záchranným klíčem přes domácí síť prošlo před restartem i po něm. Následná [zkouška záchranného režimu](docs/rescue-test.md) ověřila připojení telefonu k záchrannému AP i návrat do provozu. První přechod ze SV1.2 na tuto verzi je zatím ověřen simulací.

**Původní SV1.0 a SV1.2 vyžadují zvláštní přechod. Tento BIN na ně nenahrávejte.** Balíček nepoužívejte ani pro jiné desky, varianty s LittleFS nebo s volitelnými periferiemi.

## Začínáte se SV1.2?

Otevřete [návod na přechod ze SV1.2](docs/upgrade-sv12.md). Nejprve si zazálohujete hodiny. Potom z vlastního původního ZIPu SV1.2 a zdrojů 2.0.2 připravíte zkušební obraz se zálohou původního firmwaru. Teprve po potvrzení startu a kontrole nastavení použijete standardní 2.0.2. Verzi 2.0.1 můžete přeskočit.

## Aktualizace

1. Připravte stabilní napájení, zálohu nastavení a důvěryhodnou místní síť. Při neúspěšném startu může být nutný servis. Standardní verze nemá automatický návrat na SV1.2.
2. **Windows 10/11** – rozbalte [ZIP s aplikací a firmwarem](https://github.com/MartinDejmal/in12-releases/releases/download/v2.0.2/IN12-Update-Windows-2.0.2.zip). Spusťte IN12-Update.exe, zadejte IP a projděte párováním. Aplikace vyžaduje .NET Framework 4.8 a není digitálně podepsaná. Ověří BIN, zálohuje nastavení a budíky a před zápisem čeká na potvrzení.
3. **Jiné systémy** – stáhněte [samostatný BIN](https://github.com/MartinDejmal/in12-releases/releases/download/v2.0.2/IN12-HV1.0-2.0.2.bin). V místní správě zvolte Nastavení → Firmware → lokální firmware 2.0. Ověřte SHA-256 podle vydání. Použijte jen jednu z obou metod.
4. Neodpojujte napájení. Po restartu ověřte verzi v O projektu, čas a budíky. Pokud odpověď chybí, zápis neopakujte, nejprve ověřte IP v routeru a stav hodin.

## První start a záchranný klíč

**Ihned po aktualizaci se znovu spárujte a do dvou minut v Nastavení zvolte Stáhnout rescue.json.** Uložte soubor bezpečně mimo hodiny. Obsahuje heslo záchranné Wi-Fi a klíč k obnově. Každé hodiny mají vlastní údaje. Záloha z verze 2.0.1 je nenahradí. Při dalším spárování můžete soubor stáhnout znovu. Místní web používá HTTP.

Pokud displej selže před první zálohou nebo je vyhrazený sektor obsazený, nemusí být záchrana přes Wi-Fi dostupná. Žádné univerzální heslo neexistuje. Do veřejných hlášení neposílejte zálohy, hesla ani párovací kódy.

## Vývojová větev

Na main je připravená nevydaná verze 2.0.3 bez přednastaveného serveru pro aktualizace. Místní webová aktualizace a ArduinoOTA zůstávají dostupné. K reprodukci vydané verze 2.0.2 použijte níže uvedený zdrojový ZIP nebo přesný tag.

## Zdrojové soubory

[Zdrojový ZIP 2.0.2](https://github.com/MartinDejmal/in12-releases/releases/download/v2.0.2/IN12-Source-2.0.2.zip) · [Jak sestavit firmware a spustit testy](docs/build.md)

Zdrojové soubory firmwaru a webu najdete v [src](src/), [include](include/) a [web](web/). [boot](boot/) obsahuje zkušební zavaděč, [tools](tools/) oba průvodce a pomocné nástroje, [tests](tests/) testy a simulace.

Pro vydání 2.0.2 použijte přílohu **IN12-Source-2.0.2.zip** nebo tag `source-v2.0.2`. Původní automatický archiv *Source code* u tagu `v2.0.2` obsahuje jen tehdejší dokumentaci. Balík Relink obsahuje také licenční informace a zdroje knihoven.
