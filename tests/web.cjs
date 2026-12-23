// Run from the repository root with Playwright and a local Chrome installation.
const { chromium } = require('playwright');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const {pathToFileURL} = require('node:url');
(async () => {
  const browser = await chromium.launch({channel: 'chrome', headless:true});
  try {
    const page = await browser.newPage({viewport:{width:1080,height:720}});
    const errors = [];
    page.on('pageerror', e => errors.push(e.message));
    const file = 'web/index.html';
    const html = fs.readFileSync(file, 'utf8');
    const data = {digits:[1,2,3,4],previous:[1,2,3,4],blend:[1,1,1,1],
      colon:true,brightness:7,service:false,source:'RTC',valid:true};
    let json = data;
    await page.route('**/*', route => {
      const url = route.request().url();
      if (url === 'http://in12.test/') return route.fulfill({contentType:'text/html; charset=utf-8',body:html});
      if (url === 'http://in12.test/api/cathodes') return route.fulfill({json:Array.from({length:40},(_,i)=>i)});
      if (url === 'http://in12.test/debug') return route.fulfill({json:{build:'2.0-lab',rtcBasis:'UTC',ota:'off',
        uptimeMs:60000,heap:40960,flashBytes:4194304,rssi:-50,reset:0,readFailures:0,adc:250,display:true}});
      if (url === 'http://in12.test/api/display') return json ? route.fulfill({json}) : route.abort();
      if (url.startsWith('file:')) return route.continue();
      errors.push(url);
      return route.abort();
    });
    await page.goto('http://in12.test/');
    const mode = async name => page.waitForFunction(s=>document.querySelector('#mode').textContent===s,name,{timeout:3500});
    await mode('Hodiny');
    await page.waitForTimeout(350);
    fs.mkdirSync('build',{recursive:true});
    await page.screenshot({path:'build/panel.png',fullPage:true});
    json = {...data,digits:[1,5,2,5],previous:[1,5,2,5]};
    await page.waitForFunction(()=>document.querySelector('#visual-description').textContent==='15:25',null,{timeout:3500});
    const matrix = await page.locator('#d5 use').evaluate(el=>{
      const m = el.transform.baseVal.consolidate().matrix;
      return [el.getAttribute('href'),m.a,m.b,m.c,m.d,m.e,m.f];
    });
    assert.deepEqual(matrix,['#d2',1,0,0,-1,0,264]);
    await page.waitForTimeout(200);
    await page.locator('#clock').screenshot({path:'build/five-201.png'});
    json = data;
    await page.locator('summary').click();
    await page.getByText('2.0-lab').waitFor({timeout:3000});
    await page.locator('#counts tr').last().waitFor({timeout:3000});
    assert.deepEqual(await page.locator('#counts tr').last().locator('td').allTextContents(),['9','19','29','39']);
    assert.match(await page.locator('#diagnostics').innerText(),/40 KiB/);
    await page.locator('summary').click();
    const fixture = process.platform === 'win32' ? 'build/display_view-test.exe' : 'build/display_view-test';
    if (fs.existsSync(fixture)) {
      const [fade,service] = require('node:child_process').execFileSync(fixture,{encoding:'utf8'})
        .trim().split(/\r?\n/).map(line=>JSON.parse(line));
      json = fade;
      await page.waitForFunction(()=>document.querySelector('#visual-description').textContent==='12 40',null,{timeout:3000});
      json = service;
    } else json = {...data,digits:[-1,-1,-1,8],service:true};
    await mode('Servis katod');
    json = {...data,pairing:true,valid:false};
    await mode('Párování');
    assert(await page.locator('.active').evaluateAll(nodes=>nodes.every(n=>n.style.opacity==='0')));
    json = {...data,valid:false};
    await mode('Čas neplatný');
    json = {...data, digits:[2,4,0,42]};
    await mode('—');
    json = data;
    await mode('Hodiny');
    json = null;
    await mode('—');
    await page.setViewportSize({width:360,height:740});
    await page.goto(pathToFileURL(file).href);
    await page.locator('[data-demo=digits]').click();
    await page.waitForTimeout(800);
    await page.screenshot({path:'build/mobile.png',fullPage:true});
    await page.locator('[data-demo=service]').click();
    await mode('Servis katod');
    assert(await page.evaluate(()=>document.documentElement.scrollWidth <= innerWidth));
    assert.deepEqual(errors,[]);
    console.log('OK web, simulated API, invalid payload, reconnect, offline and mobile demo');
  } finally { await browser.close(); }
})().catch(err => {console.error(err); process.exitCode = 1;});
