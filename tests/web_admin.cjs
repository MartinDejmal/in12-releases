// Mock all device routes. The two configuration forms are validated by the native C++ decoders.
const {chromium} = require('playwright');
const {execFileSync} = require('node:child_process');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const {pathToFileURL} = require('node:url');
const win = process.platform === 'win32';
const bridge = (name,...args) => JSON.parse(execFileSync('build/'+name+(win?'.exe':''),args,{encoding:'utf8'}));
const firmware = (...args) => bridge('admin-test',...args);
const alertFirmware = (...args) => bridge('alert_settings-test',...args);
const preview = execFileSync(win?'py':'python3',['-B','-X','utf8','tools/import_sv12.py','tests/fixtures/legacy_demo.json']);
const pages = {};
for (const name of ['index','about','settings']) {
  pages[name+'.html'] = fs.readFileSync('web/'+name+'.html','utf8');
  assert.equal(/retromodding/i.test(pages[name+'.html']),name==='about');
}
(async()=>{
  const browser = await chromium.launch({channel:'chrome',headless:true});
  try {
    const page = await browser.newPage({viewport:{width:1080,height:800}});
    page.setDefaultTimeout(6000);
    const errors = [], calls = [], writes=[];
    let settings = firmware('--defaults'), bootId = '11223344';
    let alerts = alertFirmware('--defaults');
    let pairOpenCount=0, audioEnabled=false, ledEnabled=false;
    let time = {local:'2026-12-19T15:40:03',source:'RTC'};
    let timeError = '';
    let wifi = {connected:true,ssid:'Test síť',ip:'192.0.2.49',rssi:-55,recovery:true,canEdit:true,
      apName:'IN12-abcdef',apIp:'192.168.4.1',secondsLeft:240,state:'idle',scan:'idle',networks:[]};
    const token = 'a'.repeat(32);
    page.on('pageerror', e=>errors.push(e.message));
    page.on('dialog',d=>d.accept());
    await page.route('**/*',async r=>{
      const req = r.request(), url = new URL(req.url());
      if (url.protocol==='file:') return r.continue();
      try {
        assert.equal(url.origin,'http://in12.test');
        assert.equal(url.search,'');
        const path=url.pathname.slice(1);
        if (pages[path]) return r.fulfill({contentType:'text/html; charset=utf-8',body:pages[path]});
        if (path==='debug') return r.fulfill({json:{bootId}});
        const headers=req.headers();
        assert.equal(headers['x-in12'],'1');
        const post = req.method()==='POST';
        if (post) assert.equal(headers.origin,url.origin);
        const form = new URLSearchParams(req.postData()||'');
        calls.push(path);
        if(post) writes.push(path);
        if (path==='api/pair/open') {
          assert(post);
          assert.equal([...form].length,0);
          assert.equal(headers['x-in12-session'],undefined);
          ++pairOpenCount;
          if(pairOpenCount===2) return r.fulfill({status:409,json:{error:'busy'}});
          return r.fulfill({json:{ok:true}});
        }
        if (path==='api/pair') {
          assert.equal(form.get('code'),'0123');
          assert.equal(headers['x-in12-session'],undefined);
          return r.fulfill({json:{token}});
        }
        assert.equal(headers['x-in12-session'],token);
        if (path==='api/firmware' && !post) return r.fulfill({json:{ready:true,freeBytes:1044464,flashBytes:4194304,bootId,state:'idle',secondsLeft:0}});
        if (path==='api/settings' && !post) return r.fulfill({json:settings});
        if (path==='api/alerts' && !post) return r.fulfill({json:{...alerts,audioEnabled,ledEnabled}});
        if (path==='api/time' && !post) return r.fulfill({json:{...time,revision:settings.revision}});
        if (path==='api/wifi' && !post) return r.fulfill({json:wifi});
        assert(post);
        if (path==='api/settings') {
          settings = firmware(...[...form.entries()].flat());
        } else if (path==='api/alerts') {
          alerts = alertFirmware(...[...form.entries()].flat());
        } else if (path==='api/time') {
          assert.equal(form.get('confirm'),'1');
          assert.equal(Number(form.get('revision')),settings.revision);
          assert.match(form.get('local'),/^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}$/);
          assert(['0','1'].includes(form.get('writeRtc')));
          if(form.get('writeRtc')==='1') assert.equal(settings.storage,'flash');
          time={local:form.get('local'),source:'manual'};
          settings.ntpEnabled=false;settings.revision++;
          if(timeError) return r.fulfill({status:503,json:{error:timeError}});
        } else if (path==='api/wifi/scan') {
          assert.equal([...form].length,0);
          wifi.scan='done';
          wifi.networks=[{ssid:'Lab WPA2',rssi:-54,secure:true},{ssid:'Veřejná síť',rssi:-75,secure:false}];
        } else if (path==='api/wifi') {
          assert.equal(form.get('ssid'),'Lab WPA2');
          assert.equal(form.get('password'),'testpass123');
          assert.equal(form.get('remember'),'1');
          assert.equal(form.get('confirm'),'1');
          wifi={...wifi,ssid:'Lab WPA2',state:'saved'};
        } else if (path==='api/wifi/open') {
          assert.equal(form.get('confirm'),'1');
          assert.equal([...form].length,1);
          wifi={...wifi,recovery:true,canEdit:true,state:'idle',scan:'idle',secondsLeft:300,networks:[]};
        } else if (path==='api/wifi/close') {
          assert.equal([...form].length,0);
          wifi={...wifi,recovery:false,canEdit:false};
        } else if (path==='api/restart') {
          assert.equal(form.get('confirm'),'1');
          const old=bootId;
          bootId='aabbccdd';
          return r.fulfill({json:{ok:true,bootId:old}});
        } else if (path==='api/service') assert(['start','stop'].includes(form.get('action')));
        else if(path==='api/audio/stop') { assert(audioEnabled); assert.equal([...form].length,0); }
        else assert(['api/ntp','api/logout'].includes(path));
        return r.fulfill({json:{ok:true}});
      } catch(e) {errors.push(String(e));return r.abort();}
    });
    const status = word=>page.waitForFunction(term=>document.querySelector('#status').textContent.includes(term),word);
    const pair = async()=>{
      await page.fill('#code','0123');
      await page.click('#pair-button');
      await page.waitForSelector('#admin');
      await page.waitForFunction(()=>!document.querySelector('#alerts-save').disabled&&!document.querySelector('#time-save').disabled);
      await status('Nastavení načteno');
    };
    await page.goto('http://in12.test/settings.html');
    assert.equal(calls.length,0);
    await page.click('#pair-open');
    await status('Přečtěte čtyřmístný kód');
    assert(await page.locator('#admin').isHidden());
    await page.click('#pair-open');
    await status('Kód už může být zobrazen');
    await pair();
    assert(calls.includes('api/time')&&calls.includes('api/alerts')&&calls.includes('api/wifi'));
    assert.equal(await page.locator('#device-time').textContent(),'15:40:03');
    assert(await page.locator('#write-rtc').isDisabled());
    assert.match(await page.locator('#audio-output').textContent(),/vypnutý/);
    assert(await page.locator('#audio-stop').isHidden());
    assert.match(await page.locator('#led-output').textContent(),/vypnutý/);
    audioEnabled=ledEnabled=true;
    await page.click('#alerts-reload');
    await page.waitForFunction(()=>document.querySelector('#audio-output').textContent.includes('povolen'));
    assert.match(await page.locator('#led-output').textContent(),/povolen/);
    await page.click('#audio-stop');
    await status('Příkaz k zastavení zvuku byl přijat');
    audioEnabled=ledEnabled=false;
    await page.screenshot({path:'build/settings.png',fullPage:true});
    await page.fill('[name=ntpServer]','192.0.2.17');
    await page.setInputFiles('#import-file',{name:'preview.json',mimeType:'application/json',buffer:preview});
    await page.click('#import-apply');
    assert.deepEqual(writes,['api/pair/open','api/pair/open','api/pair','api/audio/stop']);
    await page.click('#save-button');
    await status('znovu načteno');
    assert.equal(settings.ntpServer,'192.0.2.17');
    assert.equal(settings.revision,2);

    await page.selectOption('[name=mode1]','1');
    for(let d=0;d<7;d++) await page.evaluate(i=>document.querySelector('#alarm1-day'+i).checked=false,d);
    await page.click('#alerts-save');
    await status('alespoň jeden den');
    assert(!writes.includes('api/alerts'));
    await page.evaluate(()=>{document.querySelector('#alarm1-day0').checked=true;document.querySelector('#alarm1-day4').checked=true;});
    await page.fill('[name=minute1]','06:23');
    await page.fill('[name=sound1]','12');
    await page.fill('[name=volume1]','19');
    await page.selectOption('#signal-interval','15');
    await page.fill('[name=signalSound]','7');
    await page.check('[name=speakHour]');
    await page.fill('#led0','#12AB34');
    await page.click('#alerts-save');
    await status('Budíky a barvy uloženy');
    assert.equal(alerts.mode1,1);
    assert.equal(alerts.minute1,383);
    assert.equal(alerts.days1,17);
    assert.equal(alerts.sound1,12);
    assert.equal(alerts.volume1,19);
    assert.equal(alerts.interval,15);
    assert.equal(alerts.signalSound,7);
    assert.equal(alerts.speakHour,true);
    assert(await page.locator('#audio-stop').isHidden());
    assert.equal(alerts.led0.toLowerCase(),'#12ab34');

    settings.revision++;
    await page.click('#time-reload');
    await page.waitForFunction(()=>document.querySelector('#time-save').disabled && document.querySelector('#time-status').textContent.includes('pásmo'));
    settings.revision--;
    await page.click('#time-reload');
    await page.click('#from-computer');
    assert.match(await page.locator('#manual-local').inputValue(),/^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}/);
    await page.fill('#manual-local','2026-12-20T08:15:30');
    await page.click('#time-save');
    await status('Místní čas nastaven');
    assert.equal(settings.ntpEnabled,false);
    assert.equal(await page.locator('[name=ntpEnabled]').isChecked(),false);
    assert.equal(await page.locator('#device-time').textContent(),'08:15:30');
    settings.storage='flash';
    await page.click('#logout');
    await page.waitForSelector('#pair-form',{state:'visible'});
    await pair();
    assert(await page.locator('#write-rtc').isEnabled());
    timeError='rtcStorage';
    await page.fill('#manual-local','2026-12-20T09:10:32');
    await page.check('#write-rtc');
    await page.click('#time-save');
    await status('jeho podklad');
    assert.equal(await page.locator('#device-time').textContent(),'09:10:32');
    timeError='';

    await page.click('#wifi-scan');
    await status('Vyhledávání dokončeno');
    await page.getByRole('button',{name:/Lab WPA2/}).click();
    assert.equal(await page.locator('#wifi-ssid').inputValue(),'Lab WPA2');
    assert(await page.getByRole('button',{name:/Veřejná síť/}).isDisabled());
    await page.fill('#wifi-password','testpass123');
    await page.check('#wifi-remember');
    await page.click('#wifi-connect');
    await status('profil uložen');
    assert.equal(await page.locator('#wifi-password').inputValue(),'');
    assert.equal(await page.locator('#wifi-current').textContent(),'Lab WPA2');
    await page.click('#wifi-close');
    await page.waitForSelector('#pair-form',{state:'visible'});
    await pair();
    assert(await page.locator('#wifi-recovery').isHidden());
    assert(await page.locator('#wifi-instructions').isVisible());
    await page.click('#wifi-open');
    await page.waitForSelector('#pair-form',{state:'visible'});
    await status('Přístupový bod otevřen');
    await page.click('#pair-open');
    await status('Přečtěte čtyřmístný kód');
    await pair();
    assert(await page.locator('#wifi-recovery').isVisible());

    for(const id of ['ntp-now','service-start','service-stop','logout']) await page.click('#'+id);
    await page.waitForSelector('#pair-form',{state:'visible'});
    await pair();
    await page.click('#restart');
    await status('potvrdily nový start');
    assert.deepEqual(writes.slice(-6),['api/ntp','api/service','api/service','api/logout','api/pair','api/restart']);
    const count = calls.length;
    await page.setViewportSize({width:360,height:740});
    await page.goto(pathToFileURL('web/index.html').href);
    for(const name of ['about','settings']) {
      await page.click('nav a[href="'+name+'.html"]');
      await page.waitForURL('**/'+name+'.html');
      assert(await page.evaluate(()=>document.documentElement.scrollWidth <= innerWidth));
      await page.screenshot({path:'build/'+name+'-mobile.png',fullPage:true});
    }
    await page.waitForFunction(()=>!document.querySelector('#alerts-save').disabled&&!document.querySelector('#time-save').disabled);
    await page.click('#save-button');
    await status('Ukázka nastavení uložena');
    await page.fill('#led7','#ABCDEF');
    await page.click('#alerts-save');
    await status('Budíky a barvy uloženy');
    assert.equal(await page.locator('#led7-picker').inputValue(),'#abcdef');
    await page.fill('#manual-local','2026-12-20T11:10');
    await page.click('#time-save');
    await status('Místní čas nastaven');
    await page.click('#wifi-scan');
    await status('Vyhledávání dokončeno');
    await page.click('#wifi-close');
    await status('Ukázka · Přístupový bod ukončen');
    await page.click('#wifi-open');
    await status('Ukázka · přístupový bod otevřen');
    assert.match(await page.locator('#audio-output').textContent(),/vypnutý/);
    assert.equal(calls.length,count);
    assert.deepEqual(errors,[]);
    console.log('OK admin pairing/open + C++ forms, optional outputs, Wi-Fi open/close, manual time, import, service, NTP, reboot and mobile demo');
  } finally {await browser.close();}
})().catch(err=>{console.error(err);process.exitCode=1;});
