// Offline HTTP mock for firmware operations. No actual device or network upload.
const {chromium}=require('playwright');
const {execFileSync}=require('node:child_process');
const {createHash}=require('node:crypto');
const assert=require('node:assert/strict');
const fs=require('node:fs');
const {pathToFileURL}=require('node:url');
const win=process.platform==='win32';
const bridge=name=>JSON.parse(execFileSync('build/'+name+(win?'.exe':''),['--defaults'],{encoding:'utf8'}));
const sha=bytes=>createHash('sha256').update(bytes).digest('hex');
const marker='IN12-HV1.0-LOCAL-I1-LAB-4M1M';
const rollbackSha='0fd3e2eb24ff50f9ab94d9d61802823ef9aff06920af9273992b4db982358415';
const mockOnly=process.argv.includes('--mock-only');
const fixture=Buffer.alloc(8192,0x88);
fixture[0]=0xe9;fixture.write(marker,128,'ascii');
const binary=mockOnly?fixture:fs.readFileSync('.pio/build/in12-lab/firmware.bin');
assert.equal(binary[0],0xe9);
assert(binary.includes(Buffer.from(marker,'ascii')));
assert(binary.length<=1044464);
const rollbackIndex=process.argv.indexOf('--sv12');
const rollback=rollbackIndex<0?null:fs.readFileSync(process.argv[rollbackIndex+1]);
if(rollback){assert.equal(rollback.length,495920);assert.equal(sha(rollback),rollbackSha);}
const footer='<html><body><div><p><a href="/">RetroModding</a> | NixieIN12 HV1.0 SV1.2</p></div></body><html>';
const rescueHtml=fs.readFileSync('web/rescue.html','utf8');
const pageHtml=fs.readFileSync('web/settings.html','utf8');
(async()=>{
  const browser=await chromium.launch({channel:'chrome',headless:true});
  try {
    const page=await browser.newPage({viewport:{width:1080,height:840}});
    page.setDefaultTimeout(7500);
    const errors=[],writes=[],calls=[];
    let bootId='11223344',imageSha256='0'.repeat(64),state='idle',secondsLeft=0,mode='reject',rolledBack=false,lostFirmwareRead=false,rootReads=0;
    let expected=fixture,expectedTarget='lab';
    const settings=bridge('admin-test'),alerts=bridge('alert_settings-test');
    const token='b'.repeat(32);
    page.on('pageerror',e=>errors.push(e.message));
    page.on('dialog',dialog=>dialog.accept());
    await page.route('**/*',async route=>{
      const req=route.request(),url=new URL(req.url());
      if(url.protocol==='file:')return route.continue();
      try {
        assert.equal(url.origin,'http://in12.test');
        const path=url.pathname.slice(1);
        if(path==='settings.html')return route.fulfill({contentType:'text/html; charset=utf-8',body:pageHtml});
        if(path==='')return route.fulfill({contentType:'text/html',body:rolledBack?(++rootReads===1?rescueHtml:footer):'<title>IN-12 2.0</title>'});
        if(path==='debug')return route.fulfill({json:{bootId,imageSha256}});
        const headers=req.headers(),post=req.method()==='POST';
        calls.push(path);
        assert.equal(headers['x-in12'],'1');
        if(post)assert.equal(headers.origin,url.origin);
        if(path==='api/pair') {
          assert.equal(new URLSearchParams(req.postData()).get('code'),'0123');
          assert.equal(headers['x-in12-session'],undefined);
          return route.fulfill({json:{token}});
        }
        assert.equal(headers['x-in12-session'],token);
        if(path==='api/device-backup'){
          assert(post); assert.equal(req.postData(),'confirm=1');
          return route.fulfill({json:{rescueKey:'1'.repeat(32),apPassword:'2'.repeat(20)}});
        }
        if(!post) {
          if(path==='api/settings')return route.fulfill({json:settings});
          if(path==='api/alerts')return route.fulfill({json:{...alerts,audioEnabled:false,ledEnabled:false}});
          if(path==='api/time')return route.fulfill({json:{local:'2026-12-19T15:40:00',source:'RTC',revision:settings.revision}});
          if(path==='api/wifi')return route.fulfill({json:{connected:true,ssid:'Lab',ip:'192.0.2.49',rssi:-45,recovery:false,canEdit:false,apName:'',apIp:'',secondsLeft:0,state:'idle',scan:'idle',networks:[]}});
          if(path==='api/firmware') {
            if(lostFirmwareRead){lostFirmwareRead=false;return route.abort();}
            return route.fulfill({json:{ready:state==='idle',freeBytes:1044464,flashBytes:4194304,bootId,state,secondsLeft}});
          }
          assert.fail('Unexpected GET '+path);
        }
        writes.push(path);
        if(path==='api/arduino') {
          const data=new URLSearchParams(req.postData());
          assert.deepEqual(Object.fromEntries(data),{size:String(expected.length),sha256:sha(expected),target:expectedTarget,confirm:'1'});
          state='arduino';secondsLeft=120;
          return route.fulfill({json:{ok:true,password:'mock-password',port:8266,secondsLeft}});
        }
        if(path==='api/arduino/close') {
          assert.equal([...new URLSearchParams(req.postData()||'')].length,0);
          state='idle';secondsLeft=0;
          return route.fulfill({json:{ok:true}});
        }
        if(path==='api/firmware') {
          assert.equal(headers['x-in12-size'],String(expected.length));
          assert.equal(headers['x-in12-sha256'],sha(expected));
          assert.equal(headers['x-in12-target'],expectedTarget);
          assert.equal(headers['x-in12-confirm'],'1');
          assert.match(headers['content-type'],/^multipart\/form-data; boundary=/);
          const body=await new Request('http://in12.test/api/firmware',{
            method:'POST',headers:{'content-type':headers['content-type']},body:req.postDataBuffer()
          }).formData();
          assert.deepEqual([...body.keys()],['firmware']);
          assert.deepEqual(Buffer.from(await body.get('firmware').arrayBuffer()),expected);
          if(mode==='reject')return route.fulfill({status:422,json:{error:'image'}});
          if(expectedTarget==='sv12')rolledBack=true;
          else {bootId=(parseInt(bootId,16)+1).toString(16).padStart(8,'0');imageSha256=mode==='mismatch'?'1'.repeat(64):sha(expected);}
          if(mode==='lost')return route.abort();
          return route.fulfill({json:{ok:true}});
        }
        assert.fail('Unexpected POST '+path);
      } catch(error) {errors.push(String(error));return route.abort();}
    });
    const status=text=>page.waitForFunction(term=>document.querySelector('#status').textContent.includes(term),text);
    async function pair(){
      await page.fill('#code','0123');await page.click('#pair-button');
      await status('Nastavení načteno');
    }
    async function select(target,bytes,name='test.bin'){
      await page.selectOption('#firmware-target',target);
      await page.setInputFiles('#firmware-file',{name,mimeType:'application/octet-stream',buffer:bytes});
      await page.waitForFunction(digest=>document.querySelector('#firmware-sha').textContent===digest,sha(bytes));
    }
    async function checks(){
      await page.check('#firmware-backup');await page.check('#firmware-power');
    }
    await page.goto('http://in12.test/settings.html');
    assert.equal(await page.evaluate(()=>window.isSecureContext),false);
    assert.equal(await page.evaluate(()=>typeof crypto.subtle),'undefined');
    assert.equal(await page.evaluate(()=>sha256(new Uint8Array())),sha(Buffer.alloc(0)));
    assert.equal(await page.evaluate(()=>sha256(new TextEncoder().encode('abc'))),sha(Buffer.from('abc')));
    assert.equal(await page.evaluate(()=>sha256(new Uint8Array(1000000).fill(97))),sha(Buffer.alloc(1000000,97)));
    assert.equal(await page.evaluate(text=>isOriginalWeb(text),rescueHtml),false);
    assert.equal(await page.evaluate(text=>isOriginalWeb(text),footer),true);
    await pair();
    const download=page.waitForEvent('download');
    await page.click('#backup-keys');
    const saved=await download;
    assert.equal(saved.suggestedFilename(),'rescue.json');
    assert.deepEqual(JSON.parse(fs.readFileSync(await saved.path(),'utf8')),
      {rescueKey:'1'.repeat(32),apPassword:'2'.repeat(20)});
    const bad=Buffer.alloc(8192,0);
    await select('lab',bad);
    await checks();assert(await page.locator('#firmware-upload').isDisabled());
    assert.match(await page.locator('#firmware-check').textContent(),/hlavičku/);
    const missingMarker=Buffer.alloc(8192,0);missingMarker[0]=0xe9;
    await select('lab',missingMarker);
    assert(await page.locator('#firmware-upload').isDisabled());
    await select('sv12',Buffer.alloc(495920,0));
    await checks();assert(await page.locator('#arduino-open').isDisabled());
    assert.match(await page.locator('#firmware-check').textContent(),/původní obraz/);
    await select('lab',fixture);
    assert.match(await page.locator('#firmware-check').textContent(),/lokálně ověřen/);
    assert(await page.locator('#firmware-upload').isDisabled());
    await checks();assert(await page.locator('#firmware-upload').isEnabled());
    await page.click('#arduino-open');await status('ArduinoOTA otevřeno');
    assert.equal(await page.locator('#arduino-password').textContent(),'mock-password');
    const timeCalls=calls.filter(path=>path==='api/time').length;
    await page.waitForTimeout(5500);
    assert.equal(calls.filter(path=>path==='api/time').length,timeCalls);
    assert(calls.filter(path=>path==='api/firmware').length>=2);
    await page.click('#arduino-close');await status('ArduinoOTA uzavřeno');
    assert(await page.locator('#arduino-panel').isHidden());
    assert.equal(await page.locator('#arduino-password').textContent(),'—');
    await checks();await page.click('#firmware-upload');await status('odmítly obraz');
    assert.equal(writes.filter(path=>path==='api/firmware').length,1);
    expected=binary;mode='lost';
    await select('lab',binary,'firmware.bin');
    assert.equal(await page.locator('#firmware-sha').textContent(),sha(binary));
    await checks();await page.click('#firmware-upload');
    await status('Nový start firmwaru 2.0 potvrzen');
    assert.equal(writes.filter(path=>path==='api/firmware').length,2);
    await pair();mode='mismatch';
    await select('lab',binary,'firmware.bin');
    await checks();await page.click('#firmware-upload');await status('SHA-256 spuštěného firmwaru nesouhlasí');
    assert.equal(writes.filter(path=>path==='api/firmware').length,3);
    await pair();mode='ok';
    await select('lab',binary,'firmware.bin');
    await checks();await page.click('#firmware-upload');await status('Nový start firmwaru 2.0 potvrzen');
    assert.equal(writes.filter(path=>path==='api/firmware').length,4);
    await pair();
    await select('lab',binary,'firmware.bin');
    await checks();await page.click('#arduino-open');await status('ArduinoOTA otevřeno');
    // Simulate an external transfer that temporarily interrupts HTTP reads.
    const writesBeforeArduinoRestart=writes.length;
    state='idle';secondsLeft=0;lostFirmwareRead=true;
    bootId=(parseInt(bootId,16)+1).toString(16).padStart(8,'0');imageSha256=sha(binary);
    await status('Nový start firmwaru 2.0 potvrzen');
    assert.equal(writes.length,writesBeforeArduinoRestart);
    if(rollback) {
      await pair();expected=rollback;expectedTarget='sv12';
      await select('sv12',rollback,'NixieIN12v1.2.bin');
      await checks();await page.click('#firmware-upload');await status('Návrat k SV1.2 potvrzen');
      assert(await page.locator('#legacy-return').isVisible());
      assert(rootReads>=2);
      assert.equal(writes.filter(path=>path==='api/firmware').length,5);
    }
    const total=calls.length;
    await page.setViewportSize({width:360,height:740});
    await page.goto(pathToFileURL('web/settings.html').href);
    await status('Místní ukázka');
    await select('lab',binary,'firmware.bin');await checks();
    assert.match(await page.locator('#firmware-check').textContent(),/Ukázka nic nenahrává/);
    assert(await page.locator('#firmware-upload').isDisabled());
    assert(await page.locator('#arduino-open').isDisabled());
    assert(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth));
    assert.equal(calls.length,total);
    assert.deepEqual(errors,[]);
    console.log('OK HTTP SHA-256, local image validation, mock multipart, ArduinoOTA, reboot evidence and offline demo'+(rollback?' + exact SV1.2':'')+(mockOnly?' (mock build)':' (actual build)'));
  } finally {await browser.close();}
})().catch(error=>{console.error(error);process.exitCode=1;});
