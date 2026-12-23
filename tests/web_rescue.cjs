// Local mock only. --sv12 path exercises the exact archived original image.
const {chromium}=require('playwright');
const {createHash}=require('node:crypto');
const assert=require('node:assert/strict');
const fs=require('node:fs');
const {pathToFileURL}=require('node:url');
const sha=bytes=>createHash('sha256').update(bytes).digest('hex');
const originalSha='0fd3e2eb24ff50f9ab94d9d61802823ef9aff06920af9273992b4db982358415';
const originalSize=495920;
const option=process.argv.indexOf('--sv12');
const original=option===-1?null:fs.readFileSync(process.argv[option+1]);
if(original){assert.equal(original.length,originalSize);assert.equal(sha(original),originalSha);}
const html=fs.readFileSync('web/rescue.html','utf8');
const footer='<html><body><div><p><a href="/">RetroModding</a> | NixieIN12 HV1.0 SV1.2</p></div></body><html>';
(async()=>{
  const browser=await chromium.launch({channel:'chrome',headless:true});
  try {
    const page=await browser.newPage({viewport:{width:1080,height:840}});
    page.setDefaultTimeout(7500);
    const errors=[],calls=[],writes=[];
    let data={rescue:false,reason:'normal',failures:0,uptimeMs:42000,flashBytes:4194304,freeBytes:1044464,bootId:'11223344',ready:true,rtcOk:true};
    let loginAttempts=0,uploadAttempts=0,rolledBack=false,rootReads=0;
    const key='1'.repeat(32),token='2'.repeat(32);
    page.on('pageerror',error=>errors.push(error.message));
    page.on('dialog',dialog=>dialog.accept());
    await page.route('**/*',async route=>{
      const req=route.request(),url=new URL(req.url());
      if(url.protocol==='file:')return route.continue();
      try {
        assert.equal(url.origin,'http://in12.test');assert.equal(url.search,'');
        const path=url.pathname.slice(1);
        if(path==='rescue')return route.fulfill({contentType:'text/html; charset=utf-8',body:html});
        if(path==='')return route.fulfill({contentType:'text/html',body:rolledBack?(++rootReads===1?html:footer):'<title>IN-12 2.0</title>'});
        const headers=req.headers();calls.push(path);
        if(path==='api/rescue'&&req.method()==='GET') {
          assert.equal(headers['x-in12-session'],undefined);
          return route.fulfill({json:data});
        }
        assert.equal(req.method(),'POST');writes.push(path);
        assert.equal(headers['x-in12'],'1');assert.equal(headers.origin,url.origin);
        if(path==='api/rescue/login') {
          assert.equal(headers['x-in12-session'],undefined);
          assert.deepEqual(Object.fromEntries(new URLSearchParams(req.postData())),{key});
          ++loginAttempts;
          if(loginAttempts===1)return route.fulfill({status:401,json:{error:'key'}});
          if(loginAttempts===2)return route.fulfill({status:429,json:{error:'locked'}});
          if(loginAttempts===3)return route.fulfill({status:409,json:{error:'busy'}});
          return route.fulfill({json:{token}});
        }
        assert.equal(headers['x-in12-session'],token);
        if(['api/rescue/enter','api/rescue/retry','api/rescue/logout'].includes(path)) {
          assert.deepEqual(Object.fromEntries(new URLSearchParams(req.postData())),{confirm:'1'});
          if(path.endsWith('/enter')) {
            assert(!data.rescue);data={...data,rescue:true,reason:'manual',failures:2,bootId:'11223345',uptimeMs:1000};
          }
          if(path.endsWith('/retry')) {
            assert(data.rescue);data={...data,rescue:false,reason:'normal',failures:0,bootId:'11223346',uptimeMs:1000};
          }
          return route.fulfill({json:{ok:true}});
        }
        if(path==='api/firmware') {
          assert(data.rescue&&original);
          assert.equal(headers['x-in12-size'],String(originalSize));
          assert.equal(headers['x-in12-sha256'],originalSha);
          assert.equal(headers['x-in12-target'],'sv12');
          assert.equal(headers['x-in12-confirm'],'1');
          assert.match(headers['content-type'],/^multipart\/form-data; boundary=/);
          const form=await new Request('http://in12.test/api/firmware',{
            method:'POST',headers:{'content-type':headers['content-type']},body:req.postDataBuffer()
          }).formData();
          assert.deepEqual([...form.keys()],['firmware']);
          assert.deepEqual(Buffer.from(await form.get('firmware').arrayBuffer()),original);
          if(++uploadAttempts===1)return route.fulfill({status:422,json:{error:'image'}});
          rolledBack=true;return route.abort(); // Successful write with lost response.
        }
        assert.fail('Unexpected path '+path);
      } catch(error) {errors.push(String(error));return route.abort();}
    });
    const status=word=>page.waitForFunction(term=>document.querySelector('#status').textContent.includes(term),word);
    async function login(word='Přihlášení k obnově úspěšné') {
      await page.fill('#key',key);await page.click('#login-button');await status(word);
      assert.equal(await page.locator('#key').inputValue(),'');
      assert(!await page.locator('body').innerText().then(text=>text.includes(key)||text.includes(token)));
      assert.deepEqual(await page.evaluate(()=>[localStorage.length,sessionStorage.length]),[0,0]);
    }
    async function select(bytes,name='archive.bin'){
      await page.setInputFiles('#firmware-file',{name,mimeType:'application/octet-stream',buffer:bytes});
      if(bytes.length===originalSize)await page.waitForFunction(digest=>document.querySelector('#firmware-sha').textContent===digest,sha(bytes));
    }
    async function checks(){await page.check('#firmware-backup');await page.check('#firmware-power');}
    await page.goto('http://in12.test/rescue');
    assert.equal(await page.evaluate(()=>window.isSecureContext),false);
    assert.equal(await page.evaluate(()=>typeof crypto.subtle),'undefined');
    assert.equal(await page.evaluate(()=>sha256(new TextEncoder().encode('abc'))),sha(Buffer.from('abc')));
    assert.equal(await page.evaluate(text=>isOriginalWeb(text),html),false);
    assert.equal(await page.evaluate(text=>isOriginalWeb(text),footer),true);
    await page.waitForFunction(()=>document.querySelector('#mode-text').textContent==='Běžný režim');
    assert(await page.locator('#admin').isHidden());
    await login('Klíč obnovy nebyl přijat');
    await login('Příliš mnoho pokusů');
    await login('provádějí jinou akci');
    await login();
    assert(await page.locator('#normal-actions').isVisible());
    assert(await page.locator('#rescue-actions').isHidden());
    await page.click('#enter');await status('Záchranný režim po restartu potvrzen');
    assert(await page.locator('#admin').isHidden());
    await login();
    assert.equal(await page.locator('#reason').textContent(),'Ruční přepnutí do záchrany');
    assert.equal(await page.locator('#rtc').textContent(),'Platná');
    await page.screenshot({path:'build/rescue.png',fullPage:true});
    await page.click('#retry');await status('Běžný režim po restartu potvrzen');
    await login();await page.click('#enter');await status('Záchranný režim po restartu potvrzen');
    await login();
    await select(Buffer.alloc(10));await checks();
    assert(await page.locator('#firmware-upload').isDisabled());
    await select(Buffer.alloc(originalSize));await checks();
    assert.match(await page.locator('#firmware-check').textContent(),/neodpovídá/);
    assert(await page.locator('#firmware-upload').isDisabled());
    assert.equal(uploadAttempts,0);
    await page.click('#logout');await status('Relace ukončena');
    await login();
    if(original) {
      await select(original);assert(await page.locator('#firmware-upload').isDisabled());
      await checks();assert(await page.locator('#firmware-upload').isEnabled());
      await page.click('#firmware-upload');await status('odmítly obraz');
      assert.equal(uploadAttempts,1);
      await checks();await page.click('#firmware-upload');await status('Návrat k původnímu firmwaru SV1.2 potvrzen');
      assert.equal(uploadAttempts,2);assert(await page.locator('#legacy-return').isVisible());assert(rootReads>=2);
    }
    const count=calls.length;
    await page.setViewportSize({width:360,height:740});
    await page.goto(pathToFileURL('web/rescue.html').href);
    await status('Místní ukázka');
    await select(original||Buffer.alloc(originalSize));await checks();
    assert(await page.locator('#firmware-upload').isDisabled());
    assert(await page.locator('#retry').isDisabled());
    assert(await page.evaluate(()=>document.documentElement.scrollWidth<=innerWidth));
    await page.screenshot({path:'build/rescue-mobile.png',fullPage:true});
    assert.equal(calls.length,count);assert.deepEqual(errors,[]);
    console.log('OK rescue login, statuses, enter/retry/logout, plain HTTP SHA, file restrictions and mobile demo'+(original?' + exact SV1.2 mock upload':' (original image optional)'));
  } finally {await browser.close();}
})().catch(error=>{console.error(error);process.exitCode=1;});
