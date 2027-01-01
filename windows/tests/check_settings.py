"""Run the actual bundled Settings HTML on a disposable, local WebView2 page."""
import json, re, subprocess, sys, tempfile
from pathlib import Path

root = Path(__file__).resolve().parents[1]
source = (root/'src/search_internal_pages.h').read_text(encoding='utf8')
html = ''.join(re.findall(r'R"SHTML\((.*?)\)SHTML"',source,re.S)).replace("__SEARCH_NONCE__", "dGVzdC1vbmx5")
probe = """
try {
  let pages=0, minGap=100, inputs=0;
  for(const dark of [false,true]){
    for(const page of SETTINGS_PAGES.flat()){
      STATE.page=page.id;
      render();
      document.documentElement.setAttribute('data-theme',dark?'dark':'light');
      const el=document.querySelector('#railSearch'), icon=el.parentNode.querySelector('svg');
      const cs=getComputedStyle(el);
      const gap=el.getBoundingClientRect().left+parseFloat(cs.borderLeftWidth)+parseFloat(cs.paddingLeft)-icon.getBoundingClientRect().right;
      if (!Number.isFinite(gap) || gap < 6 || icon.getBoundingClientRect().width===0) throw Error(page.id+' icon gap '+gap);
      minGap=Math.min(minGap,gap);
      for(const s of document.querySelectorAll('select')) {
        inputs++;
        if (s.getBoundingClientRect().width<=0) throw Error(page.id+' collapsed dropdown');
      }
      ++pages;
    }
  }
  const owners=new Map();
  for(const page of SETTINGS_PAGES.flat()){
    STATE.page=page.id;
    render();
    for(const field of document.querySelectorAll('#view [data-key]')){
      const key=field.dataset.key;
      if(owners.has(key) && owners.get(key)!==page.id) throw Error('duplicated '+key);
      owners.set(key,page.id);
    }
  }
  const passwords=document.querySelectorAll('#rail [data-page="passwords"],#rail [data-route="passwords"]');
  if(passwords.length!==1 || owners.get('passwords.save')!=='passwords') throw Error('password controls');
  STATE.page='themes';
  render();
  if(!document.querySelector('[data-rpc="chooseBackground"]') || document.querySelector('[data-rpc="removeBackground"]')) throw Error('image picker');
  STATE.homeImage='/9j/2Q==';
  renderView();
  document.querySelector('[data-val="image"]').click();
  if(!document.querySelector('.preview').style.backgroundImage.includes('data:image/jpeg;base64,') ||
     !document.querySelector('[data-rpc="removeBackground"]')) throw Error('image preview');
  STATE.homeImage='';
  document.querySelector('[data-val="forest"]').click();
  if(STATE.prefs['home.theme']!=='forest') throw Error('forest');
  const start=document.querySelector('[data-key="home.start"]');
  start.click();
  const editor=document.querySelector('#colorEditor');
  if(!editor||editor.hidden||document.querySelector('input[type=color]')) throw Error('inline colors');
  const color=editor.querySelector('.hex');
  color.value='#579ace';
  color.dispatchEvent(new Event('input',{bubbles:true}));
  if(editor.querySelector('[type=range]').value!=='87') throw Error('channel conversion');
  editor.requestSubmit();
  if(STATE.prefs['home.theme']!=='custom'||STATE.prefs['home.start']!=='#579ace') throw Error('custom');
  document.querySelector('[data-key="home.end"]').click();
  document.querySelector('[data-action="sampleColor"]').click();
  document.querySelector('[data-action="cancelColor"]').click();
  if(STATE.prefs['home.end']) throw Error('cancel color');
  const form=document.querySelector('form.links');
  form.elements[0].value='Example';
  form.elements[1].value='https://example.org';
  form.requestSubmit();
  if(STATE.prefs['home.links']?.[0]?.url!=='https://example.org/') throw Error('shortcut');
  document.querySelector('[data-action="unlink"]').click();
  if(STATE.prefs['home.links'].length) throw Error('remove shortcut');
  STATE.page='keyboard';
  STATE.bindings=[{name:'New tab',original:'Ctrl+T',key:'F2'},{name:'History',original:'Ctrl+H',key:'Ctrl+H'}];
  STATE.prefs['keyboard.bindings']={'Ctrl+T':'F2'};
  STATE.keyChoices=['F2','Ctrl+T','Ctrl+H'];
  render();
  const sel=document.querySelector('[data-change="shortcut"]');
  if(sel.value!=='F2'||!sel.options[2].disabled||sel.options[1].disabled) throw Error('binding conflict');
  STATE.page='passwords';
  STATE.profileName='<img class="unsafe">';
  render();
  if(document.querySelector('.unsafe')|| !document.querySelector('[data-rpc="signInOptions"]')||
     !document.querySelector('[data-rpc="clearPasswords"]')) throw Error('password page');
  if(!document.querySelector('[data-rpc="openManager"]')) throw Error('missing openManager');
  STATE.managerUnlocked=true;
  STATE.managerEntries=[{origin:'https://example.com',user:'alice'}];
  STATE.pmEditIndex=-1;
  render();
  for(const rpc of ['managerLock','importLogins','exportLogins'])
    if(!document.querySelector('[data-rpc="'+rpc+'"]')) throw Error('missing unlocked '+rpc);
  if(!document.querySelector('#pmForm')||!document.querySelector('[data-action="confirmEraseLogins"]')||
     !document.querySelector('[data-action="pmEdit"]')) throw Error('manager form');
  STATE.pmQuery='alice';
  STATE.pmReveal={index:0,password:'fixture'};
  hydrateInternalPage({route:'settings',page:'themes'});
  if(STATE.managerUnlocked || STATE.managerEntries.length || STATE.pmReveal || STATE.pmQuery) throw Error('manager did not relock');
  render();
  STATE.page='notifications';
  STATE.permissions=[{host:'https://sample.test',kind:'notifications',decision:'allow'}];
  render();
  if(owners.get('notifications.ask')!=='notifications'||owners.get('notifications.paused')!=='notifications'||
      document.querySelector('.notification-rule select')?.value!=='allow') throw Error('notifications');
  STATE.page='extensions';
  STATE.extensionActive=false;
  render();
  if (!document.querySelector('[data-rpc="loadExtension"]')) throw Error('missing opt-in');
  STATE.extensionRequested=true;
  render();
  if (document.querySelector('[data-rpc="loadExtension"]') || !document.querySelector('[data-rpc="disableExtensionSupport"]')) throw Error('bad pending state');
  STATE.extensionActive=true;
  STATE.extensions=[{id:'a'.repeat(32),name:'<img alt="unsafe">',enabled:true}];
  render();
  if(document.querySelector('bdi img') || !document.querySelector('[data-rpc="disableExtension"]')) throw Error('extension list');
  const actions=[...document.querySelectorAll('.actions')];
  if(actions.length!==2) throw Error('missing action columns');
  for(const width of ['740px','540px','310px']){
    const view=document.getElementById('view');
    view.style.width=width;
    for(let col of [0,1]) {
      const rects=actions.map(el=>el.children[col].getBoundingClientRect());
      if(Math.abs(rects[0].left-rects[1].left)>1||Math.abs(rects[0].width-rects[1].width)>1)
        throw Error('misaligned buttons '+width);
      if(actions.some(a=>a.children[col].scrollWidth>a.children[col].clientWidth+1)) throw Error('button clipped '+width);
    }
    view.style.width='';
  }
  STATE.extensionRequested=false;
  render();
  if (document.querySelector('[data-rpc="loadExtension"]')?.textContent!=='Keep enabled') throw Error('bad opt-out state');
  document.documentElement.dataset.layoutCheck=JSON.stringify({pages,minGap,inputs});
} catch(e) {document.documentElement.dataset.layoutCheck=String(e);}
"""
html=html.replace('</script>',probe+'</script>')
with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as folder:
    # First test the actual executable's internal host. A standalone HTML
    # fixture alone cannot detect a stale executable or a routing failure.
    internal=Path(folder)/'internal.json'
    subprocess.run([sys.argv[1],'--bench','search://settings/extensions',str(internal)],check=True,timeout=40)
    actual=json.loads(internal.read_text())['probe']
    print(actual)
    assert actual['origin']=='https://search.internal' and actual['page']=='Extensions'
    assert actual['versioned'] and actual['enable'] and actual['gap'] >= 6
    for route, title in [('sappion://settings/themes','Themes'), ('sappion://settings/notifications','Notifications'), ('search://passwords','Passwords'),
                         ('sappion://settings/keyboard','Keyboard & Mouse')]:
        subprocess.run([sys.argv[1],'--bench',route,str(internal)],check=True,timeout=40)
        current=json.loads(internal.read_text())['probe']
        print(current)
        assert current['page']==title and current['passwords']==1
        if title=='Themes': assert current['swatches']==12
        if title.startswith('Keyboard'): assert current['bindings'] >= 35
    src=Path(folder)/'settings.html'
    out=Path(folder)/'settings.json'
    src.write_text(html,encoding='utf8')
    subprocess.run([sys.argv[1],'--bench',src.as_uri(),str(out)],check=True,timeout=40)
    result=json.loads(out.read_text())['probe']['layout']
    print(result)
    assert result and json.loads(result)['pages']>=20, 'Settings did not render'
