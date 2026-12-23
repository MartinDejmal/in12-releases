# Digitronové hodiny IN-12 · firmware pro HV1.0

[Vydání 2.0.3](https://github.com/MartinDejmal/in12-releases/releases/tag/v2.0.3) · [Český manuál](https://github.com/MartinDejmal/in12-releases/releases/download/v2.0.3/IN12-Manual-CS-2.0.3.pdf)

Pro čtyřmístné hodiny IN-12 HV1.0 s ESP8266, 4 MiB flash, základním profilem 4M1M a místní aktualizací řady 2.0. Navazuje na původní hodiny RetroModding. Verze 2.0.3 odstraňuje přednastavenou adresu centrálního serveru z webu a kontroly nabídek. Místní webové aktualizace a ArduinoOTA zůstávají dostupné.

**Přechod z 2.0.2** – stáhněte [ZIP pro Windows](https://github.com/MartinDejmal/in12-releases/releases/download/v2.0.3/IN12-Update-Windows-2.0.3.zip), rozbalte ho celý a spusťte přiloženou aplikaci. Dosavadní rescue.json uschovejte. Po aktualizaci porovnejte údaje s novým exportem.

Na jednom kusu HV1.0 byl [ověřen přechod z 2.0.2 na 2.0.3](docs/acceptance-203.md) včetně zachování nastavení, budíků a obou záchranných údajů. [Zkouška záchranného režimu](docs/rescue-test.md) popisuje ověřený stav 2.0.2.

**Původní SV1.0 a SV1.2 vyžadují zvláštní přechod. Tento BIN na ně nenahrávejte.** Balíček nepoužívejte ani pro jiné desky, varianty s LittleFS nebo s volitelnými periferiemi.

## Začínáte se SV1.2?

Otevřete [návod na přechod ze SV1.2](docs/upgrade-sv12.md). Nejprve si zazálohujete hodiny. Potom z vlastního původního ZIPu SV1.2 a zdrojů 2.0.3 připravíte zkušební obraz se zálohou původního firmwaru. Teprve po potvrzení startu a kontrole nastavení použijete standardní 2.0.3. Verzi 2.0.1 můžete přeskočit.

## Aktualizace

1. Připravte stabilní napájení, zálohu nastavení a důvěryhodnou místní síť. Při neúspěšném startu může být nutný servis. Standardní verze nemá automatický návrat na SV1.2.
2. **Windows 10/11** – rozbalte [ZIP s aplikací a firmwarem](https://github.com/MartinDejmal/in12-releases/releases/download/v2.0.3/IN12-Update-Windows-2.0.3.zip). Spusťte IN12-Update.exe, zadejte IP a projděte párováním. Aplikace vyžaduje .NET Framework 4.8 a není digitálně podepsaná. Ověří BIN, zálohuje nastavení a budíky a před zápisem čeká na potvrzení.
3. **Jiné systémy** – stáhněte [samostatný BIN](https://github.com/MartinDejmal/in12-releases/releases/download/v2.0.3/IN12-HV1.0-2.0.3.bin). V místní správě zvolte Nastavení → Firmware → lokální firmware 2.0. Ověřte SHA-256 podle vydání. Použijte jen jednu z obou metod.
4. Neodpojujte napájení. Po restartu ověřte verzi v O projektu, čas a budíky. Pokud odpověď chybí, zápis neopakujte, nejprve ověřte IP v routeru a stav hodin.

## První start a záchranný klíč

**Ihned po aktualizaci se znovu spárujte a do dvou minut v Nastavení zvolte Stáhnout rescue.json.** Uložte soubor bezpečně mimo hodiny. Obsahuje heslo záchranné Wi-Fi a klíč k obnově. Každé hodiny mají vlastní údaje. Záloha z verze 2.0.1 je nenahradí. Při dalším spárování můžete soubor stáhnout znovu. Místní web používá HTTP.

Pokud displej selže před první zálohou nebo je vyhrazený sektor obsazený, nemusí být záchrana přes Wi-Fi dostupná. Žádné univerzální heslo neexistuje. Do veřejných hlášení neposílejte zálohy, hesla ani párovací kódy.

## Zdrojové soubory

[Zdrojový ZIP 2.0.3](https://github.com/MartinDejmal/in12-releases/releases/download/v2.0.3/IN12-Source-2.0.3.zip) · [Jak sestavit firmware a spustit testy](docs/build.md)

Zdrojové soubory firmwaru a webu najdete v [src](src/), [include](include/) a [web](web/). [boot](boot/) obsahuje zkušební zavaděč, [tools](tools/) oba průvodce a pomocné nástroje, [tests](tests/) testy a simulace.

Pro vydání 2.0.3 použijte přílohu **IN12-Source-2.0.3.zip** nebo tag `v2.0.3`. Balík Relink obsahuje také licenční informace a zdroje knihoven.
