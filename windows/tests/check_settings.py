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
    src=Path(folder)/'settings.html'
    out=Path(folder)/'settings.json'
    src.write_text(html,encoding='utf8')
    subprocess.run([sys.argv[1],'--bench',src.as_uri(),str(out)],check=True,timeout=40)
    result=json.loads(out.read_text())['probe']['layout']
    print(result)
    assert result and json.loads(result)['pages']>=20, 'Settings did not render'
