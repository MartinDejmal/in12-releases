// Mock HTTP, no network or device writes. C++ bridge only supplies defaults.
const {chromium}=require('playwright');
const {execFileSync}=require('node:child_process');
const assert=require('node:assert/strict');
const fs=require('node:fs');
const {pathToFileURL}=require('node:url');
const win=process.platform==='win32';
const bridge=name=>JSON.parse(execFileSync('build/'+name+(win?'.exe':''),['--defaults'],{encoding:'utf8'}));
const pages={};
for(const name of ['index','settings','about','rescue'])pages[name+'.html']=fs.readFileSync('web/'+name+'.html','utf8');
(async()=>{
  const browser=await chromium.launch({channel:'chrome',headless:true});
  try {
    const page=await browser.newPage({viewport:{width:1080,height:840}});
    page.setDefaultTimeout(7500);
    const failures=[],writes=[];
    let settings={...bridge('admin-test'),storage:'flash'},alerts={...bridge('alert_settings-test'),storage:'flash'};
    let rtc={rtcBasis:'unknown',rtcValid:true,rtcEvidence:'unknown',rtcRaw:'2026-12-19T15:40:00',rtcOffsetMinutes:null};
    let rtcError='',mismatch=false;
    const token='b'.repeat(32);
    const applyForm=(form,current)=>{
      assert.equal(Number(form.get('revision')),current.revision);
      const next={...current,revision:current.revision+1};
      for(const [field,value] of form){
        if(field==='revision')continue;
        assert(Object.hasOwn(current,field));assert(!['storage','consumed'].includes(field));
        next[field]=typeof current[field]==='boolean'?value==='1':typeof current[field]==='number'?Number(value):value;
      }
      return next;
    };
    page.on('pageerror',error=>failures.push(error.message));
    page.on('dialog',dialog=>dialog.accept());
    await page.route('**/*',async route=>{
      const req=route.request(),url=new URL(req.url());
      if(url.protocol==='file:')return route.continue();
      try {
        assert.equal(url.origin,'http://in12.test');
        const path=url.pathname.slice(1);
        if(pages[path])return route.fulfill({contentType:'text/html; charset=utf-8',body:pages[path]});
        if(path==='api/display')return route.fulfill({json:{digits:[1,6,4,0],previous:[1,6,4,0],blend:[1,1,1,1],colon:true,brightness:5,service:false,source:'NTP',valid:true}});
        if(path==='api/cathodes')return route.fulfill({json:Array(40).fill(0)});
        if(path==='debug')return route.fulfill({json:{build:'I2c-test',rtcRead:'oscillatorStopped',rtcCalendarBus:'ok',rtcStatusBus:'ok',
            clockBank:64,clockFree:0,clockSlots:['committed','blank'],rtcAutoInit:'waitingForNtp',alertBank:255,alertGeometry:false,
            alertSlots:Array(4).fill('unchecked'),bootId:'11223344',rtcBasis:rtc.rtcBasis,rtcValid:rtc.rtcValid,storage:settings.storage,alertStorage:alerts.storage,uptimeMs:60000,heap:40960,flashBytes:4194304,rssi:-55,reset:0,readFailures:0,adc:250,display:true,ota:'off'}});
        const headers=req.headers(),post=req.method()==='POST';
        assert.equal(headers['x-in12'],'1');if(post)assert.equal(headers.origin,url.origin);
        const form=new URLSearchParams(req.postData()||'');
        if(post)writes.push(path);
        if(path==='api/pair') {assert.equal(headers['x-in12-session'],undefined);return route.fulfill({json:{token}});}
        assert.equal(headers['x-in12-session'],token);
        if(!post) {
          if(path==='api/settings')return route.fulfill({json:settings});
          if(path==='api/alerts')return route.fulfill({json:{...alerts,audioEnabled:false,ledEnabled:false}});
          if(path==='api/time')return route.fulfill({json:{local:'2026-12-19T16:40:00',source:'NTP',revision:settings.revision,...rtc}});
          if(path==='api/wifi')return route.fulfill({json:{connected:true,ssid:'Lab',ip:'192.0.2.49',rssi:-45,recovery:false,canEdit:false,apName:'',apIp:'',secondsLeft:0,state:'idle',scan:'idle',networks:[]}});
          if(path==='api/firmware')return route.fulfill({json:{ready:true,freeBytes:1044464,flashBytes:4194304,bootId:'11223344',state:'idle',secondsLeft:0}});
        } else {
          if(path==='api/settings') {
            assert.notEqual(settings.storage,'blocked');settings=applyForm(form,settings);
            if(mismatch)settings.ntpServer='mismatch.test';
          } else if(path==='api/alerts') {
            assert.notEqual(alerts.storage,'blocked');alerts=applyForm(form,alerts);
          } else if(path==='api/rtc') {
            assert.equal(settings.storage,'flash');
            assert.deepEqual([...form.keys()].sort(),['basis','confirm','revision']);
            assert.equal(form.get('confirm'),'1');assert.equal(Number(form.get('revision')),settings.revision);
            const basis=form.get('basis');assert(['unknown','local','utc'].includes(basis));
            assert(rtc.rtcValid||basis==='unknown');
            if(rtcError)return route.fulfill({status:422,json:{error:rtcError}});
            settings.revision++;
            rtc={...rtc,rtcBasis:basis,rtcEvidence:basis==='unknown'?'unknown':'manual',rtcOffsetMinutes:basis==='local'?60:basis==='utc'?0:null};
          } else if(path==='api/logout') {}
          else assert.fail('Unexpected POST '+path);
          return route.fulfill({json:{ok:true}});
        }
        assert.fail('Unexpected request '+path);
      } catch(error) {failures.push(String(error));return route.abort();}
    });
    const status=word=>page.waitForFunction(term=>document.querySelector('#status').textContent.includes(term),word);
    async function pair(){await page.fill('#code','0123');await page.click('#pair-button');await status('Nastavení načteno');}
    async function reload(){await page.reload();await pair();}
    await page.goto('http://in12.test/settings.html');await pair();
    assert.match(await page.locator('#settings-storage-state').innerText(),/flash/);
    assert.match(await page.locator('#alerts-storage-state').innerText(),/flash/);
    assert.equal(await page.locator('#device-time').innerText(),'16:40:00');
    assert.match(await page.locator('#rtc-raw').innerText(),/15:40:00/);
    assert.match(await page.locator('#rtc-valid').innerText(),/Platné/);
    assert.match(await page.locator('#rtc-basis').innerText(),/Neurčena/);
    assert.equal(await page.locator('#rtc-offset').innerText(),'Neznámý');
    assert.deepEqual(writes,['api/pair']);
    await page.fill('[name=ntpServer]','192.0.2.17');await page.click('#save-button');
    await status('Trvalá paměť flash');assert.equal(settings.ntpServer,'192.0.2.17');
    await page.fill('#led0','#123456');await page.click('#alerts-save');
    await status('Budíky a barvy uloženy');assert.equal(alerts.led0,'#123456');
    assert.match(await page.locator('#status').innerText(),/flash/);
    await page.selectOption('#rtc-basis-select','local');await page.click('#rtc-basis-save');
    await status('Interpretace RTC uložena');
    assert.equal(rtc.rtcRaw,'2026-12-19T15:40:00');
    assert.match(await page.locator('#rtc-basis').innerText(),/Místní čas/);
    assert.match(await page.locator('#rtc-offset').innerText(),/UTC\+01:00/);
    assert.equal(writes.filter(p=>p==='api/time').length,0);
    rtcError='ambiguous';await page.selectOption('#rtc-basis-select','utc');await page.click('#rtc-basis-save');
    await status('dvojznačný');assert.equal(rtc.rtcBasis,'local');rtcError='';
    rtc={...rtc,rtcEvidence:'pending',rtcValid:false,rtcRaw:''};
    await page.click('#time-reload');
    await page.waitForFunction(()=>document.querySelector('#rtc-evidence').textContent.includes('Nedokončený'));
    assert(await page.locator('#rtc-basis-select option[value=local]').evaluate(option=>option.disabled));
    assert(await page.locator('#rtc-basis-select option[value=utc]').evaluate(option=>option.disabled));
    await page.selectOption('#rtc-basis-select','unknown');await page.click('#rtc-basis-save');
    await status('Interpretace RTC uložena');assert.equal(rtc.rtcBasis,'unknown');
    settings.storage='ram';alerts.storage='blocked';await reload();
    assert.match(await page.locator('#settings-storage-state').innerText(),/RAM/);
    assert.match(await page.locator('#alerts-storage-state').innerText(),/zablokováno/);
    assert(await page.locator('#save-button').isEnabled());assert(await page.locator('#alerts-save').isDisabled());
    assert(await page.locator('#rtc-basis-save').isDisabled());assert(await page.locator('#write-rtc').isDisabled());
    await page.fill('[name=ntpServer]','ram.test');await page.click('#save-button');await status('Dočasná paměť RAM');
    mismatch=true;await page.fill('[name=ntpServer]','mismatch-before.test');await page.click('#save-button');
    await status('jiné hodnoty');mismatch=false;
    settings.storage='blocked';alerts.storage='flash';rtc={...rtc,rtcEvidence:'conflict'};
    await reload();assert(await page.locator('#save-button').isDisabled());assert(await page.locator('#alerts-save').isEnabled());
    assert(await page.locator('[name=ntpServer]').isDisabled());assert(await page.locator('#write-rtc').isDisabled());
    assert.match(await page.locator('#rtc-note').innerText(),/rozporu/);
    await page.screenshot({path:'build/persistence.png',fullPage:true});
    const count=writes.length;
    await page.goto('http://in12.test/index.html');await page.locator('summary').click();
    await page.waitForFunction(()=>document.querySelector('#diagnostics').textContent.includes('Úložiště nastavení'));
    const debug=await page.locator('#diagnostics').innerText();
    assert(debug.includes('Výpadek oscilátoru')&&debug.includes('uložený / volný')&&debug.includes('banka 64')&&debug.includes('Čeká na čas'));
    assert(debug.includes('Neplatné rozložení flash')&&debug.includes('ok / ok'));
    assert(debug.includes('Zablokováno')&&debug.includes('Trvale · flash')&&debug.includes('Neplatné'));
    await page.setViewportSize({width:360,height:740});await page.goto(pathToFileURL('web/settings.html').href);
    await status('Místní ukázka');assert(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth));
    assert.equal(writes.length,count);assert.deepEqual(failures,[]);
    console.log('OK persistence RAM/flash/blocked, reload verification, RTC metadata/confirmation, invalid read, conflict and mobile demo');
  } finally {await browser.close();}
})().catch(error=>{console.error(error);process.exitCode=1;});
