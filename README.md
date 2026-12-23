# Digitronové hodiny IN-12 · firmware pro HV1.0

[Předběžné vydání 2.0.2](https://github.com/MartinDejmal/in12-releases/releases/tag/v2.0.2) · [Český manuál](https://github.com/MartinDejmal/in12-releases/releases/download/v2.0.2/IN12-Manual-CS-2.0.2.pdf)

Pro čtyřmístné hodiny IN-12 HV1.0 s ESP8266, 4 MiB flash, základním profilem 4M1M a místní aktualizací řady 2.0. Navazuje na původní hodiny RetroModding. Toto vydání prošlo simulací, na fyzických hodinách zatím ověřeno nebylo.

**Původní SV1.0 a SV1.2 vyžadují zvláštní přechod. Tento BIN na ně nenahrávejte.** Balíček nepoužívejte ani pro jiné desky, varianty s LittleFS nebo s volitelnými periferiemi.

## Aktualizace

1. Připravte stabilní napájení, zálohu nastavení a důvěryhodnou místní síť. Při neúspěšném startu může být nutný servis. Standardní verze nemá automatický návrat na SV1.2.
2. **Windows 10/11** – rozbalte [ZIP s aplikací a firmwarem](https://github.com/MartinDejmal/in12-releases/releases/download/v2.0.2/IN12-Update-Windows-2.0.2.zip). Spusťte IN12-Update.exe, zadejte IP a projděte párováním. Aplikace vyžaduje .NET Framework 4.8 a není digitálně podepsaná. Ověří BIN, zálohuje nastavení a budíky a před zápisem čeká na potvrzení.
3. **Jiné systémy** – stáhněte [samostatný BIN](https://github.com/MartinDejmal/in12-releases/releases/download/v2.0.2/IN12-HV1.0-2.0.2.bin). V místní správě zvolte Nastavení → Firmware → lokální firmware 2.0. Ověřte SHA-256 podle vydání. Použijte jen jednu z obou metod.
4. Neodpojujte napájení. Po restartu ověřte verzi v O projektu, čas a budíky. Pokud odpověď chybí, zápis neopakujte, nejprve ověřte IP v routeru a stav hodin.

## První start a záchranný klíč

**Ihned po aktualizaci se znovu spárujte a do dvou minut v Nastavení zvolte Stáhnout rescue.json.** Uložte soubor bezpečně mimo hodiny. Obsahuje heslo záchranné Wi-Fi a klíč k obnově. Každé hodiny mají vlastní údaje. Záloha z verze 2.0.1 je nenahradí. Při dalším spárování můžete soubor stáhnout znovu. Místní web používá HTTP.

Pokud displej selže před první zálohou nebo je vyhrazený sektor obsazený, nemusí být záchrana přes Wi-Fi dostupná. Žádné univerzální heslo neexistuje. Do veřejných hlášení neposílejte zálohy, hesla ani párovací kódy.

## Distribuce

Stahujte přílohy v Releases. Automatický archiv zdrojů tohoto repozitáře obsahuje pouze dokumentaci. Balík Relink obsahuje licenční informace, zdroje knihoven a objektové soubory pro opětovné sestavení s jádrem ESP8266 Arduino 3.1.2.
