# Ověření přechodu z 2.0.2 na 2.0.3

23. 12. 2026 · jeden kus IN-12 HV1.0, ESP8266, 4 MiB, základní profil 4M1M · [Vydání 2.0.3](https://github.com/MartinDejmal/in12-releases/releases/tag/v2.0.3)

Po uživatelské instalaci ze standardní verze 2.0.2 byl ověřen běžící obraz na stejných hodinách. SHA-256 z diagnostiky odpovídá veřejnému BIN o velikosti 448 512 B.

`382104874800f7a2d9035fa532d6b321c21f0792f2533a5838516666bced6410`

| Kontrola | Výsledek |
|---|---|
| Start po aktualizaci | Po více než minutě normální a zdravý stav, žádný neúspěšný start |
| Nastavení | Všech 19 polí odpovídá záloze před aktualizací |
| Budíky, oznámení a LED | Všech 32 polí odpovídá záloze |
| Záchranné údaje | Nový export po spárování se v obou hodnotách přesně shoduje se zálohou z 2.0.2 |
| Přihlášení k obnově | Uložený klíč fungoval přes domácí síť. Obě relace řádně ukončeny |
| Čas | NTP synchronizováno, RTC bez chyb čtení |
| Web | Po dekompresi jsou settings.html i about.html z hodin shodné se zdrojovým ZIPem vydání. Původní adresa aktualizačního serveru na stránkách chybí |

Obě konfigurace byly načteny z flash. Nebylo třeba nic obnovovat ani měnit. Zkouška nezahrnovala další restart, přepnutí do záchranného režimu, připojení k jeho Wi-Fi ani přímý přechod ze SV1.2. [Samostatná zkouška záchranného režimu](rescue-test.md) se týká 2.0.2.
