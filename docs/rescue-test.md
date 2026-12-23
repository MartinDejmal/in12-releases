# Ověření záchranného režimu IN-12

23. 12. 2026 · základní HV1.0, ESP8266, 4 MiB, standardní firmware 2.0.2

Na jednom kusu proběhla celá zkouška bez přenosu firmwaru. Vyžaduje uložený soubor rescue.json z konkrétních hodin. Předem ověřte, že znáte adresu hodin v domácí síti a obě hodnoty v souboru máte dostupné i bez displeje. Údaje uchovávejte mimo Git. Místní web používá HTTP.

1. Na domácí síti otevřete web hodin s cestou `/rescue`. Přihlaste se pomocí `rescueKey` a zvolte **Restartovat do záchrany**. Po restartu je zhasnutý displej očekávaný.
2. Telefon připojte k **IN12-Rescue-xxxxxx** pomocí `apPassword`. Ponechte připojení i bez internetu. Jde o jinou síť než běžná konfigurační IN12-xxxxxx. Otevřete **http://192.168.4.1/rescue** a ověřte přihlášení k obnově.
3. V záchranné správě se přihlaste klíčem a zvolte **Zkusit běžný start**. Nevybírejte soubor ani návrat na SV1.2. Správa je dostupná také na domácí adrese, pokud se hodiny dokázaly připojit k routeru.
4. Po restartu má záchranná síť zmizet. Připojte telefon zpět k domácí síti. Ověřte ciferník a po více než minutě stav na `/api/rescue` s hodnotami `rescue=false`, `healthy=true` a `failures=0`.

## Výsledek na fyzických hodinách

Přepnutí a návrat byly ovládány přes LAN. Telefon se připojil k záchrannému AP a otevřel přihlašovací stránku přes 192.168.4.1. Klíč byl ověřen přes LAN v běžném režimu, v záchraně i po návratu. Po návratu se zobrazil správný čas a záchranná síť zmizela. Obě konfigurace byly načtené z flash, NTP synchronizované a RTC bez chyb čtení. Otisk firmwaru se nezměnil.

Zkouška nekryla přihlášení klíčem přímo přes AP, provoz bez routeru, vyvolání poruchy, automatickou detekci selhání startu ani zápis záložního obrazu.
