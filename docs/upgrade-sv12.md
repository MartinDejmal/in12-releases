# Ze SV1.2 na 2.0.3 ve dvou krocích

[Úvod](../README.md) · [Stažení 2.0.3](https://github.com/MartinDejmal/in12-releases/releases/tag/v2.0.3) · [Zdrojové soubory 2.0.3](https://github.com/MartinDejmal/in12-releases/releases/download/v2.0.3/IN12-Source-2.0.3.zip)

**SV1.2 → zkušební 2.0.3 s možností návratu → standardní 2.0.3.** Oba nové obrazy ukazují stejnou verzi. Liší se zavaděčem a otiskem. Meziverze 2.0.1 není potřeba.

Pouze pro NixieIN12 HV1.0, SV1.2, ESP8266 se 4 MiB flash, DIO 40 MHz a odpovídajícím rozložením 4M1M. Web SV1.2 sám kapacitu flash nedokládá. Při nejisté variantě skončete u zálohy. Přechod ze SV1.2 přes zkušební obraz 2.0.3 prošel simulací. Na jedné skutečné desce byl dříve ověřen přechod ze standardní 2.0.1 na standardní 2.0.2. Na stejném kusu byl [ověřen i přechod z 2.0.2 na 2.0.3](acceptance-203.md). Změna zavaděče při prvním přenosu může při výpadku napájení vyžadovat fyzickou obnovu. Pokud to nelze přijmout, nezapisujte.

| Výchozí stav | Správný postup |
|---|---|
| Původní SV1.2 | První přenos výhradně přes `tools/transition.py` podle tohoto návodu. |
| Nepotvrzená zkušební 2.0.3 | Dokončete Wi-Fi a vyčkejte na potvrzení. Nic dalšího neposílejte. |
| Potvrzená zkušební 2.0.3 | Po kontrole a záloze pokračujte bodem 6. |
| Standardní 2.0.x | Přeskočte přechodový balík. Použijte [běžnou aktualizaci](../README.md#aktualizace). |

## 1. Připravte počítač a soubory

Použijte Windows 10/11, PowerShell 7, Python 3 s příkazem `py` a PlatformIO Core ve výchozí složce uživatele. Rozbalte **IN12-Source-2.0.3.zip** do nové složky. Otevřete v ní PowerShell vedle `platformio.ini`. Příkazy níže spouštějte ve stejném okně. Po každé chybě zastavte postup.

- Připravte originální archiv SV1.2 s jediným BIN o velikosti 495 920 B. SHA-256 rozbaleného BIN musí být `0fd3e2eb24ff50f9ab94d9d61802823ef9aff06920af9273992b4db982358415`. Původní firmware se do balíku vkládá jako záloha. Veřejný archiv jej neobsahuje. Bez něj lze provést jen čtecí část.
- Připravte telefon u hodin, přístup do domácí Wi-Fi 2,4 GHz a stabilní napájení. Počítač i hodiny musí být ve stejné důvěryhodné podsíti bez izolace klientů. V routeru rezervujte současnou adresu hodin pro jejich MAC. Během pokusu neměňte síť počítače.
- Při prvním sestavení PlatformIO stahuje nástroje. Přidejte nativní kompilátor pro simulátor, pokud ho ještě nemáte. Když není `pio` na PATH, použijte `& "$HOME/.platformio/penv/Scripts/pio.exe"` místo `pio`.

```powershell
pio pkg install --global --tool platformio/toolchain-gccmingw32@1.50100.0
```

## 2. Zálohujte SV1.2 bez zápisu

```powershell
$ip = Read-Host 'IPv4 adresa hodin bez http://'
py -B -X utf8 tools/transition.py $ip
```

Zkontrolujte hlášení o HV1.0 SV1.2 a cestu k souboru `SV12-….json` v `%LOCALAPPDATA%\IN12\Zalohy`. Uložte si jeho kopii mimo pracovní složku. Záloha není úplný obraz flash a neobsahuje heslo Wi-Fi. Pokud některé formuláře chybějí, poznamenejte si hodnoty z hodin, zvlášť budíky a oznámení.

```powershell
$backup = Read-Host 'Úplná cesta k ověřenému JSON bez uvozovek'
py -B -X utf8 tools/import_sv12.py $backup
```

Projděte náhled a varování. Původní soubor ponechte beze změny.

## 3. Sestavte a prověřte přechodový balík

```powershell
$archive = Read-Host 'Úplná cesta k původnímu ZIP SV1.2 bez uvozovek'
./tools/prepare_sv12.ps1 -Archive $archive
```

Skript nekontaktuje hodiny. Sestaví oba profily, porovná otisk běžného BIN s vydáním, zkontroluje SV1.2, spustí testy, simulaci zavaděče i přenos přes místní smyčku počítače. Pokračujte jen po zprávě **Příprava dokončena**. Pokud otisk nesouhlasí, ověřte [prostředí sestavení](build.md), kontrolu nevynechávejte.

Balík `build/I2e/IN12-I2e.trial` o velikosti 1 028 096 B zpracuje přímo průvodce. Nesdílejte ho a neodesílejte ručně. Soubor `.pio/build/in12-trial/firmware.bin` je pouze mezivýsledek. **Samostatný veřejný BIN ani IN12-Update.exe v této fázi nepoužívejte.**

## 4. První přenos a Wi-Fi

```powershell
py -B -X utf8 tools/transition.py $ip --send
```

1. Průvodce znovu zálohuje nastavení a ověří sestavení. Po kontrole cíle, napájení a zálohy zadejte `I2E`. Zapne se Dev mode. Původní ArduinoOTA může být dočasně bez hesla.
2. **Jen na výzvu před přenosem** odpojte napájení na několik sekund, připojte a po startu SV1.2 napište `HOTOVO`. Průvodce zkontroluje MAC a ArduinoOTA. Pokud Windows vyžádá přístup pro Python, povolte příchozí spojení jen v soukromé síti.
3. Po zahájení přenosu ponechte napájení připojené i při zhasnutí displeje. Průvodce odešle obraz jednou a následně pouze čte stav. Pokud se hodiny připojí samy, přejděte k bodu 5.
4. Objeví-li se síť **IN12-xxxxxx**, připojte se telefonem. Heslo tvoří čtyři číslice bez dvojtečky a poté čtyři s dvojtečkou. Otevřete přímo **http://192.168.4.1/settings.html**. Zvolte **Zobrazit kód na hodinách** a do minuty zadejte nový čtyřmístný kód.
5. Ve Wi-Fi nastavte domácí síť, zaškrtněte **Zapamatovat síť**, zvolte **Zkusit připojení** a po úspěchu **Ukončit přístupový bod**. Servisní síť je otevřená pět minut. Dokončete nastavení co nejdříve, aby zbývala minuta pro kontrolu stabilního startu.

## 5. Potvrďte start, klíče a nastavení

Vyčkejte na hlášení průvodce **Potvrzená 2.0**. Kontroluje shodu MAC, profilu a otisku běžící aplikace, `trialConfirmed=true` a `ota=local`. Samotných 100 % přenosu nestačí. Při neúspěchu čtěte postup níže.

1. Přes domácí síť se znovu spárujte ve webovém Nastavení. Do dvou minut stáhněte **rescue.json** a bezpečně uschovejte mimo počítač používaný pro přenos. Bez funkční zálohy nepokračujte. Jde o jiné údaje než zálohu nastavení.
2. Po kontrole náhledu vytvořte soubor pro import. Následující příkaz přepíše případný předchozí výstup v `build`.

```powershell
py -B -X utf8 tools/import_sv12.py $backup --output build/import-2.json --confirm
```

3. V **Import nastavení** otevřete `build/import-2.json`, zkontrolujte náhled, vyberte **Použít do formuláře** a potom **Uložit nastavení**. Zkontrolujte adresu NTP serveru. Pro ČR nastavte posun 60 minut a evropské pravidlo letního času.
4. Budíky, oznámení a barvy zkontrolujte ručně podle původní zálohy a části `extras`. Uložte je zvlášť. Dev mode se nepřenáší. Ověřte obě úložiště ve flash, čas i jas. Přes správu restartujte hodiny a ověřte zachování nastavení.

## 6. Přechod na standardní 2.0.3

**Tímto krokem končí automatický návrat na SV1.2.** Pokud zatím potřebujete zkušební zavaděč, zde se zastavte. Potvrzená zkušební aplikace se sama po běžném restartu nevrátí na původní firmware.

Rozbalte samostatný [balíček pro Windows](https://github.com/MartinDejmal/in12-releases/releases/download/v2.0.3/IN12-Update-Windows-2.0.3.zip). Spusťte `IN12-Update.exe`, zadejte IP, ověřte otisk, potvrďte `ANO`, zadejte párovací kód a po ověření zálohy potvrďte `NAHRAT`. Alternativou je místní webová aktualizace běžným BIN podle [manuálu](manual-cs.html). Zvolte jen jednu metodu.

Po restartu musí `/debug` hlásit verzi 2.0.3 a `imageSha256` rovný `382104874800f7a2d9035fa532d6b321c21f0792f2533a5838516666bced6410`. Znovu se spárujte, stáhněte záchranný soubor a ověřte shodu obou údajů. Zkontrolujte čas, NTP, budíky a jas.

## Pokud přechod nedoběhne

- **Chyba před přenosem** – opravte příčinu. Při dostupné SV1.2 zkontrolujte Dev mode na `/d`. Pokud se změnil, obnovte původní hodnotu a po skončení průvodce restartujte napájení.
- **Nejasný výsledek přenosu** – neopakujte zápis. Průvodce může sledovat stav asi 23 minut. Ověřte IP a MAC v routeru, displej a dostupné sítě. Jiná IP může znamenat, že běžící obraz není na sledované adrese.
- **Návrat SV1.2** – po neúspěšných startech může zkušební zavaděč obnovit původní obraz. Ověřte původní web, nastavení i Dev mode. Pokud se hodiny vůbec neozývají, nezkoušejte další přenos naslepo.
- **Po instalaci standardní verze** je návrat možný ručně přes funkční správu nebo záchranný režim s ověřeným původním BIN. Pokud zařízení nespustí ani záchranu, může být nutný servis.
