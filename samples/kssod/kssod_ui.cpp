/*
 //
 // DEKAF(tm): Lighter, Faster, Smarter (tm)
 //
 // Copyright (c) 2026, Ridgeware, Inc.
 //
 // +-------------------------------------------------------------------------+
 // | /\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\|
 // |/+---------------------------------------------------------------------+/|
 // |/|                                                                     |/|
 // |\|  ** THIS NOTICE MUST NOT BE REMOVED FROM THE SOURCE CODE MODULE **  |\|
 // |/|                                                                     |/|
 // |\|   OPEN SOURCE LICENSE                                               |\|
 // |/|                                                                     |/|
 // |\|   Permission is hereby granted, free of charge, to any person       |\|
 // |/|   obtaining a copy of this software and associated                  |/|
 // |\|   documentation files (the "Software"), to deal in the              |\|
 // |/|   Software without restriction, including without limitation        |/|
 // |\|   the rights to use, copy, modify, merge, publish,                  |\|
 // |/|   distribute, sublicense, and/or sell copies of the Software,       |/|
 // |\|   and to permit persons to whom the Software is furnished to        |\|
 // |/|   do so, subject to the following conditions:                       |/|
 // |\|                                                                     |\|
 // |/|   The above copyright notice and this permission notice shall       |/|
 // |\|   be included in all copies or substantial portions of the          |\|
 // |/|   Software.                                                         |/|
 // |\|                                                                     |\|
 // |/|   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY         |/|
 // |\|   KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE        |\|
 // |/|   WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR           |/|
 // |\|   PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS        |\|
 // |/|   OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR          |/|
 // |\|   OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR        |\|
 // |/|   OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE         |/|
 // |\|   SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.            |\|
 // |/|                                                                     |/|
 // |/+---------------------------------------------------------------------+/|
 // |\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/\/ |
 // +-------------------------------------------------------------------------+
 */

// kssod_ui.cpp
//
// The HTML user interface for the kssod sample, built with dekaf2's html::
// (KWebObjects) and html::ui:: (KWebUI) C++ builders. Kept separate from
// kssod.cpp so that file can focus purely on the OpenID Connect protocol wiring.
// The DOM escapes text nodes, so user-supplied values can't break out into markup.

#include "kssod_ui.h"

#include <dekaf2/web/objects/kwebobjects.h>
#include <dekaf2/web/ui/kwebui.h>
#include <dekaf2/util/qrcode/kqrcode.h>
#include <dekaf2/crypto/auth/ktotp.h>           // KTOTP::URI() for the enrolment QR
#include <dekaf2/web/url/kmime.h>
#include <dekaf2/rest/framework/krestserver.h>
#include <dekaf2/http/protocol/khttp_header.h>
#include <dekaf2/data/json/kjson.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/core/strings/kwords.h>        // KSimpleSpacedWords (role string -> tokens)
#include <dekaf2/crypto/encoding/kencode.h>    // KEncode::URL for query values in links
#include <dekaf2/crypto/encoding/kbase64.h>    // KBase64Url: the ID of a passkey in a form

using namespace dekaf2;

//=============================================================================
//  HTML rendering (KWebObjects / KWebUI)
//=============================================================================

constexpr KStringView CSS =
	// theme palette via CSS variables; the dark override only swaps the values
	":root{--bg:#f5f5f7;--surface:#fff;--text:#1d1d1f;--muted:#888;--label:#444;"
	      "--border:#eee;--input-border:#ccc;--th:#666;--primary:#0b5fff;--primary-h:#0a4fd0;"
	      "--secondary-bg:#e5e5ea;--secondary-fg:#333;--secondary-h:#d8d8dd;--shadow:rgba(0,0,0,.08);"
	      "--warn-bg:#fdecea;--warn-border:#f1b0b7;--warn-fg:#8a1f1f}"
	"html[data-theme=dark]{--bg:#15171a;--surface:#1f2227;--text:#e6e6e6;--muted:#9aa0a6;--label:#c2c6cc;"
	      "--border:#33373d;--input-border:#474d55;--th:#9aa0a6;--primary:#3b82f6;--primary-h:#2f6fe0;"
	      "--secondary-bg:#33373d;--secondary-fg:#e6e6e6;--secondary-h:#3d424a;--shadow:rgba(0,0,0,.45);"
	      "--warn-bg:#3a1d1d;--warn-border:#7a2a2a;--warn-fg:#f3b0b0}"
	"*{box-sizing:border-box}"
	"body{font-family:system-ui,-apple-system,sans-serif;margin:0;background:var(--bg);color:var(--text)}"
	"nav.nav{display:flex;gap:1rem;align-items:center;background:var(--primary);padding:.8rem 1.2rem}"
	"nav.nav a{color:#fff;text-decoration:none;font-size:.95rem}"
	"nav.nav a.brand{font-weight:700;margin-right:auto}"
	"nav.nav .navuser{color:rgba(255,255,255,.8);font-size:.9rem;padding-left:1rem;border-left:1px solid rgba(255,255,255,.25)}"
	// sign-out is a form button (a POST, see BeginPage) that has to look and sit
	// like the links next to it: no block margins from <form>, none of the global
	// button padding/margin, the links' font and colour
	"nav.nav form.navform{margin:0;display:inline-flex;align-items:center}"
	"nav.nav button.linklike{margin:0;padding:0;background:transparent;border:0;color:#fff;font:inherit;font-size:.95rem;cursor:pointer;line-height:inherit}"
	"nav.nav button.linklike:hover,nav.nav a:hover{text-decoration:underline}"
	"button.themetoggle{margin:0;padding:.3rem;background:transparent;color:#fff;border:0;border-radius:6px;cursor:pointer;display:inline-flex;align-items:center}"
	"button.themetoggle:hover{background:rgba(255,255,255,.18)}"
	"button.themetoggle svg{width:1.2rem;height:1.2rem}"
	".themetoggle .icon-sun{display:none}"
	"html[data-theme=dark] .themetoggle .icon-moon{display:none}"
	"html[data-theme=dark] .themetoggle .icon-sun{display:inline}"
	"main.wrap{max-width:46rem;margin:2rem auto;padding:0 1rem}"
	"main.wrap.wide{max-width:72rem}"  // table-heavy admin pages get more room
	".card{background:var(--surface);border-radius:12px;box-shadow:0 1px 6px var(--shadow);margin-bottom:1.5rem;overflow:hidden}"
	".card-header{padding:.9rem 1.3rem;border-bottom:1px solid var(--border)}"
	".card-header h3{margin:0;font-size:1.15rem}"
	".card-body{padding:1.3rem}.card-footer{padding:.9rem 1.3rem;border-top:1px solid var(--border)}"
	"h3{font-size:1.05rem;margin:1.4rem 0 .4rem}"
	"label{display:block;margin:.6rem 0;font-size:.9rem;color:var(--label)}"
	"input,textarea,select{display:block;width:100%;padding:.5rem;margin-top:.25rem;border:1px solid var(--input-border);"
	      "border-radius:6px;font:inherit;background:var(--surface);color:var(--text)}"
	"input[type=checkbox]{width:auto;display:inline-block;margin:0 .4rem 0 0}"
	"label.role{display:inline-block;width:auto;margin:.2rem 1.2rem .2rem 0;color:var(--text)}"
	"button{margin-top:.8rem;padding:.5rem 1rem;background:var(--primary);color:#fff;border:0;border-radius:6px;cursor:pointer;font-size:.9rem}"
	"button:hover{background:var(--primary-h)}"
	"table{width:100%;border-collapse:collapse;margin:.5rem 0}"
	"th,td{text-align:left;padding:.5rem .6rem;border-bottom:1px solid var(--border);font-size:.88rem;vertical-align:top}"
	"th{color:var(--th);font-weight:600}"
	"td form{margin:0;display:inline-block;vertical-align:middle}td button{margin:0;padding:.3rem .6rem;background:#c0392b;font-size:.8rem}"
	"td button.secondary{background:#6b7280}"
	".actions{display:flex;gap:.6rem;align-items:center;margin-top:1.2rem}"
	".actions button{margin-top:0}"
	"a.btn{display:inline-block;padding:.5rem 1rem;border-radius:6px;background:var(--secondary-bg);color:var(--secondary-fg);text-decoration:none;font-size:.9rem}"
	"a.btn:hover{background:var(--secondary-h)}"
	// compact button-links inside table cells (e.g. Manage / Edit), sized to match the row Delete button
	"td a.btn{padding:.3rem .6rem;font-size:.8rem;margin-right:.4rem;white-space:nowrap;vertical-align:middle}"
	".tiles{display:grid;grid-template-columns:repeat(auto-fill,minmax(9rem,1fr));gap:1rem;margin-top:1rem}"
	".tile{aspect-ratio:1/.85;display:flex;flex-direction:column;align-items:center;"
	      "padding:1.2rem;border-radius:12px;background:var(--primary);color:#fff;text-decoration:none;transition:background .15s}"
	".tile:hover{background:var(--primary-h)}"
	".tile-icon{flex:1;display:flex;align-items:center;justify-content:center}"
	".tile-icon svg{width:3.4rem;height:3.4rem}"
	".tile-sub{font-size:.85rem;opacity:.9;text-align:center}"
	"p.back{margin-top:1.5rem}p.back a{color:var(--primary);text-decoration:none;display:inline-flex;align-items:center;gap:.35rem}"
	"p.back svg{width:1.05rem;height:1.05rem}"
	".subtitle{color:var(--muted);font-size:.85rem;margin:-.3rem 0 .8rem}"
	".help{font-size:.8rem;color:var(--muted);margin:.2rem 0 .8rem}"
	// show the client-secret field only when the app is marked confidential (has a
	// backend). Using :not(:has(...)) means that if a browser lacks :has() the
	// whole rule is dropped and the field simply stays visible - a safe fallback.
	"form:not(:has(input[name=confidential]:checked)) .secretfield{display:none}"
	"details.add{margin-top:1.5rem;border-top:1px solid var(--border);padding-top:1rem}"
	"details.add summary{display:inline-block;cursor:pointer;padding:.5rem 1rem;background:var(--primary);color:#fff;border-radius:6px;font-size:.9rem;list-style:none}"
	"details.add summary::-webkit-details-marker{display:none}"
	"details.add[open]>summary{background:var(--primary-h);margin-bottom:.8rem}"
	".warnbox{background:var(--warn-bg);border:1px solid var(--warn-border);color:var(--warn-fg);border-radius:8px;padding:1rem 1.2rem;margin:.5rem 0 1rem}"
	".warnbox p{margin:.45rem 0}.warnbox strong{font-weight:700}"
	"button.danger{background:#c0392b}button.danger:hover{background:#a93226}"
	"a{color:var(--primary)}.err{color:#e06c75}.ok{color:#3fae5a}.muted{color:var(--muted);font-size:.85rem}"
	// audit page: the filter form lays its fields out in a row, the table stays readable
	// filter form: every control gets the same explicit height (a <select> ignores
	// padding for its height in WebKit), so labels and fields line up on one edge;
	// the buttons sit in a row of their own instead of dangling below the dates
	".filter{display:flex;flex-wrap:wrap;gap:.6rem 1rem;align-items:flex-end}.filter label{display:flex;flex-direction:column;font-size:.85rem;margin:0}"
	".filter input,.filter select{min-width:8rem;height:2.4rem;box-sizing:border-box;margin-top:.25rem;font:inherit;font-size:.9rem}"
	".filter .field{display:flex;flex-direction:column;font-size:.85rem;color:var(--label)}"
	".filter .fieldhead{display:flex;justify-content:space-between;align-items:center;gap:.6rem}"
	".filter .neg{display:inline-flex;flex-direction:row;align-items:center;gap:.25rem;margin:0;font-size:.8rem;color:var(--muted)}"
	".filter .neg input{min-width:0;height:auto;margin:0}"
	".filter-actions{flex-basis:100%;display:flex;gap:.6rem;align-items:center;margin-top:.2rem}.filter-actions button{margin-top:0}"
	".pager{display:flex;gap:.6rem;align-items:center;margin-top:.8rem}"
	"table.audit td{white-space:nowrap;font-size:.85rem}table.audit td:last-child{white-space:normal;max-width:28rem}"
	".mono{font-family:ui-monospace,monospace;font-size:.82rem;word-break:break-all}"
	// 2FA: the enrolment key shown big and selectable, and the one-time backup codes grid
	".keybox{font-family:ui-monospace,monospace;font-size:1.15rem;letter-spacing:.12em;background:var(--secondary-bg);"
	      "color:var(--text);padding:.7rem 1rem;border-radius:8px;text-align:center;user-select:all;word-break:break-all;margin:.4rem 0}"
	".codes{display:grid;grid-template-columns:repeat(2,1fr);gap:.4rem .8rem;font-family:ui-monospace,monospace;font-size:1rem;"
	      "background:var(--secondary-bg);padding:1rem 1.2rem;border-radius:8px;margin:.6rem 0}"
	".otp{width:100%;font-family:ui-monospace,monospace;font-size:1.4rem;letter-spacing:.3em;text-align:center}"
	".badge{display:inline-block;font-size:.78rem;font-weight:600;padding:.15rem .55rem;border-radius:999px}"
	".badge.on{background:#1f7a3f;color:#fff}.badge.off{background:var(--secondary-bg);color:var(--muted)}"
	// the enrolment QR: always dark-on-white (a QR must keep that contrast), with a
	// white quiet-zone padding so it scans even in dark mode
	// passkeys: the sign-in button above the password form, the message of the page
	// script, and the password form that is folded while the page asks for a passkey
	".passkey{margin-bottom:1rem;padding-bottom:1rem;border-bottom:1px solid var(--border)}"
	".passkey button{margin-top:0}.passkey button.secondary{background:#6b7280}"
	"#passkey-msg:empty{display:none}"
	"#password-login summary{cursor:pointer;color:var(--primary);font-size:.9rem}"
	".qr{text-align:center;margin:.8rem 0}"
	".qr svg{width:12rem;height:12rem;background:#fff;padding:.5rem;border-radius:8px}";

// theme persistence (localStorage) + toggle. The early IIFE applies the saved
// theme during head parsing so there is no flash before the body paints.
constexpr KStringView THEME_JS =
	"(function(){try{if(localStorage.getItem('kssod-theme')==='dark')"
	"document.documentElement.setAttribute('data-theme','dark');}catch(e){}})();"
	"function kssodToggleTheme(){var d=document.documentElement,k=d.getAttribute('data-theme')==='dark';"
	"try{if(k){d.removeAttribute('data-theme');localStorage.setItem('kssod-theme','light');}"
	"else{d.setAttribute('data-theme','dark');localStorage.setItem('kssod-theme','dark');}}catch(e){}}"
	// fill the client-secret field with 32 random bytes hex-encoded (browser CSPRNG)
	"function kssodGenSecret(){var a=new Uint8Array(32);crypto.getRandomValues(a);"
	"var h=Array.from(a,function(b){return b.toString(16).padStart(2,'0');}).join('');"
	"var e=document.getElementById('client_secret_field');if(e)e.value=h;}"
	// confirm an admin-checkbox toggle before submitting; revert the box on cancel
	"function kssodConfirmAdmin(c){var m=c.checked?'Make this user an administrator?':'Remove administrator rights from this user?';"
	"if(confirm(m)){c.form.submit();}else{c.checked=!c.checked;}}";

// Passkeys (WebAuthn): the browser side of the two ceremonies. The server sends the
// options with all binary values in base64url, and takes the response the same way.
// The conversions are written out here, as not every browser has
// PublicKeyCredential.parseCreationOptionsFromJSON() and toJSON().
constexpr KStringView PASSKEY_JS =
	// bytes to base64url, and back
	"function kssodB64(a){var b=new Uint8Array(a),s='';for(var i=0;i<b.length;i++)s+=String.fromCharCode(b[i]);"
	"return btoa(s).replace(/\\+/g,'-').replace(/\\//g,'_').replace(/=+$/,'');}"
	"function kssodBytes(s){s=s.replace(/-/g,'+').replace(/_/g,'/');while(s.length%4)s+='=';"
	"var r=atob(s),b=new Uint8Array(r.length);for(var i=0;i<r.length;i++)b[i]=r.charCodeAt(i);return b.buffer;}"
	// a JSON request to one of our routes: the answer, or an error with the message of the server
	"function kssodPost(u,d){return fetch(u,{method:'POST',credentials:'same-origin',"
	"headers:{'Content-Type':'application/json'},body:JSON.stringify(d)}).then(function(r){"
	"return r.json().catch(function(){return {};}).then(function(j){"
	"if(!r.ok)throw new Error(j.message||'The request failed.');return j;});});}"
	"function kssodPasskeyMsg(t){var e=document.getElementById('passkey-msg');if(e)e.textContent=t;}"
	"function kssodPasskeyError(e){var n=e&&e.name;"
	"kssodPasskeyMsg(n==='NotAllowedError'?'The passkey request was cancelled or timed out.':"
	"n==='InvalidStateError'?'This device has a passkey for this account already.':"
	"(e&&e.message)||'The passkey request failed.');}"
	"function kssodPasskeyIDs(l){(l||[]).forEach(function(c){c.id=kssodBytes(c.id);});}"
	// what the authenticator made of a sign-in request, for the server
	"function kssodAssertion(c){var r=c.response;return {id:c.id,rawId:kssodB64(c.rawId),type:c.type,"
	"response:{clientDataJSON:kssodB64(r.clientDataJSON),authenticatorData:kssodB64(r.authenticatorData),"
	"signature:kssodB64(r.signature),userHandle:r.userHandle?kssodB64(r.userHandle):''}};}"
	// sign in: no user name, the authenticator offers the passkeys it has for this site.
	// bSuggest: do not ask now, but offer the passkeys among the suggestions that the
	// browser shows for the user name field - that request waits until one is chosen,
	// and has to be aborted before another one starts
	"var kssodSuggest=null;"
	"function kssodPasskeyGet(bSuggest){"
	"return kssodPost('/login/passkey/options',{}).then(function(o){var p=o.options,ch=p.challenge,q={publicKey:p};"
	"p.challenge=kssodBytes(ch);kssodPasskeyIDs(p.allowCredentials);"
	"if(bSuggest){kssodSuggest=new AbortController();q.mediation='conditional';q.signal=kssodSuggest.signal;}"
	"return navigator.credentials.get(q).then(function(c){"
	"return kssodPost('/login/passkey',{challenge:ch,credential:kssodAssertion(c)});});"
	"}).then(function(j){try{sessionStorage.removeItem('kssod-passkey-skip');}catch(x){}"
	"window.location.href=j.redirect||'/';});}"
	// the form for user name and password, where the page had folded it
	"function kssodShowPassword(){var d=document.getElementById('password-login'),u=document.getElementById('username');"
	"if(d&&!d.open){d.open=true;if(u)u.focus();}}"
	// the button
	"function kssodPasskeyLogin(){kssodPasskeyMsg('');if(kssodSuggest){kssodSuggest.abort();kssodSuggest=null;}"
	"kssodPasskeyGet(false).catch(function(e){kssodPasskeyError(e);kssodShowPassword();});}"
	// the suggestions: only what the server said is a message, the browser may end
	// such a request at any time
	"function kssodPasskeySuggest(){var P=window.PublicKeyCredential;"
	"if(!P||!P.isConditionalMediationAvailable||kssodSuggest)return;"
	"P.isConditionalMediationAvailable().then(function(b){if(b&&!kssodSuggest)"
	"kssodPasskeyGet(true).catch(function(e){if(e&&e.name==='Error')kssodPasskeyError(e);});}).catch(function(){});}"
	// the login page: ask for the passkey at once where the last sign-in was with one
	// (data-auto) - but not again in a tab in which that was cancelled or refused
	"function kssodPasskeyStart(){var d=document.getElementById('passkey-login'),s=false;if(!d)return;"
	"if(!d.getAttribute('data-auto')){kssodPasskeySuggest();return;}"
	"try{s=sessionStorage.getItem('kssod-passkey-skip')==='1';}catch(x){}"
	"if(s){kssodShowPassword();kssodPasskeySuggest();return;}"
	"kssodPasskeyGet(false).catch(function(e){try{sessionStorage.setItem('kssod-passkey-skip','1');}catch(x){}"
	"if(e&&e.name==='Error')kssodPasskeyError(e);kssodShowPassword();kssodPasskeySuggest();});}"
	// the step after the password, for an account that requires a passkey: the
	// browser asks for the passkeys of that account only. The page asks at once,
	// and its button asks again.
	"function kssodPasskeyStep(){var d=document.getElementById('passkey-step');if(!d)return;"
	"var t=d.getAttribute('data-pending');kssodPasskeyMsg('');"
	"kssodPost('/login/2fa/passkey/options',{pending:t}).then(function(o){var p=o.options;"
	"p.challenge=kssodBytes(p.challenge);kssodPasskeyIDs(p.allowCredentials);"
	"return navigator.credentials.get({publicKey:p}).then(function(c){"
	"return kssodPost('/login/2fa/passkey',{pending:t,credential:kssodAssertion(c)});});"
	"}).then(function(j){try{sessionStorage.removeItem('kssod-passkey-skip');}catch(x){}"
	"window.location.href=j.redirect||'/';}).catch(kssodPasskeyError);}"
	// have the authenticator create a passkey from the options of the server: what
	// it made of them, for the server
	"function kssodPasskeyCreate(p){p.challenge=kssodBytes(p.challenge);p.user.id=kssodBytes(p.user.id);"
	"kssodPasskeyIDs(p.excludeCredentials);"
	"return navigator.credentials.create({publicKey:p}).then(function(c){var r=c.response;"
	"return {id:c.id,rawId:kssodB64(c.rawId),type:c.type,"
	"response:{clientDataJSON:kssodB64(r.clientDataJSON),attestationObject:kssodB64(r.attestationObject),"
	"transports:r.getTransports?r.getTransports():[]}};});}"
	// add a passkey to the signed-in account, confirmed with the password
	"function kssodPasskeyAdd(f){kssodPasskeyMsg('');"
	"kssodPost('/account/passkeys/options',{password:f.password.value}).then(function(o){var ch=o.options.challenge;"
	"return kssodPasskeyCreate(o.options).then(function(c){"
	"return kssodPost('/account/passkeys/add',{challenge:ch,name:f.name.value,credential:c});});"
	"}).then(function(){window.location.href='/account';}).catch(kssodPasskeyError);return false;}"
	// the first passkey of the account, as the last step of a sign-in
	"function kssodPasskeyNew(f){var t=f.pending.value;kssodPasskeyMsg('');"
	"kssodPost('/login/passkey/new/options',{pending:t}).then(function(o){"
	"return kssodPasskeyCreate(o.options).then(function(c){"
	"return kssodPost('/login/passkey/new',{pending:t,name:f.name.value,credential:c});});"
	"}).then(function(j){window.location.href=j.redirect||'/';}).catch(kssodPasskeyError);return false;}"
	// the first passkey of the account, with the mailed link and the password
	"function kssodPasskeySetup(f){var t=f.token.value;kssodPasskeyMsg('');"
	"kssodPost('/passkey-setup/options',{token:t,password:f.password.value}).then(function(o){var ch=o.options.challenge;"
	"return kssodPasskeyCreate(o.options).then(function(c){"
	"return kssodPost('/passkey-setup/add',{token:t,challenge:ch,name:f.name.value,credential:c});});"
	"}).then(function(j){window.location.href=j.redirect||'/login';}).catch(kssodPasskeyError);return false;}"
	// a browser without WebAuthn does not show what it cannot do
	"document.addEventListener('DOMContentLoaded',function(){"
	"if(window.PublicKeyCredential){kssodPasskeyStart();kssodPasskeyStep();return;}"
	"if(document.getElementById('passkey-step')||document.getElementById('passkey-new'))kssodPasskeyMsg('This browser cannot use passkeys.');"
	"['passkey-login','passkey-add','passkey-step','passkey-new'].forEach(function(i){var e=document.getElementById(i);if(e)e.style.display='none';});"
	"kssodShowPassword();});";

// Inline outline icons (Feather-style, stroke=currentColor so they pick up the
// tile's white text colour). Recognisable admin iconography: people, app grid,
// shield-with-check (access).
constexpr KStringView SVG_USERS  = R"(<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round"><path d="M17 21v-2a4 4 0 0 0-4-4H5a4 4 0 0 0-4 4v2"/><circle cx="9" cy="7" r="4"/><path d="M23 21v-2a4 4 0 0 0-3-3.87"/><path d="M16 3.13a4 4 0 0 1 0 7.75"/></svg>)";
constexpr KStringView SVG_APPS   = R"(<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round"><rect x="3" y="3" width="7" height="7" rx="1"/><rect x="14" y="3" width="7" height="7" rx="1"/><rect x="14" y="14" width="7" height="7" rx="1"/><rect x="3" y="14" width="7" height="7" rx="1"/></svg>)";
constexpr KStringView SVG_ACCESS = R"(<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round"><path d="M12 22s8-4 8-10V5l-8-3-8 3v7c0 6 8 10 8 10z"/><path d="m9 12 2 2 4-4"/></svg>)";
constexpr KStringView SVG_BACK   = R"(<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><line x1="19" y1="12" x2="5" y2="12"/><polyline points="12 19 5 12 12 5"/></svg>)";
// theme-toggle glyphs: moon shown in light mode (-> go dark), sun in dark mode
constexpr KStringView SVG_MOON   = R"(<svg class="icon-moon" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><path d="M21 12.79A9 9 0 1 1 11.21 3 7 7 0 0 0 21 12.79z"/></svg>)";
constexpr KStringView SVG_SUN    = R"(<svg class="icon-sun" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round"><circle cx="12" cy="12" r="5"/><line x1="12" y1="1" x2="12" y2="3"/><line x1="12" y1="21" x2="12" y2="23"/><line x1="4.22" y1="4.22" x2="5.64" y2="5.64"/><line x1="18.36" y1="18.36" x2="19.78" y2="19.78"/><line x1="1" y1="12" x2="3" y2="12"/><line x1="21" y1="12" x2="23" y2="12"/><line x1="4.22" y1="19.78" x2="5.64" y2="18.36"/><line x1="18.36" y1="5.64" x2="19.78" y2="4.22"/></svg>)";
constexpr KStringView SVG_MAIL   = R"(<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round"><rect x="2" y="4" width="20" height="16" rx="2"/><path d="m22 7-10 6L2 7"/></svg>)";
constexpr KStringView SVG_AUDIT  = R"(<svg viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="1.7" stroke-linecap="round" stroke-linejoin="round"><path d="M4 4h16v16H4z"/><path d="M8 9h8M8 13h8M8 17h5"/></svg>)";
//-----------------------------------------------------------------------------
void SendPage(KRESTServer& HTTP, html::Page& Page, uint16_t iStatus = 200)
//-----------------------------------------------------------------------------
{
	Page.Generate();
	HTTP.SetStatus(iStatus);
	HTTP.Response.Headers.Set(KHTTPHeader::CONTENT_TYPE, KMIME::HTML_UTF8);
	HTTP.SetRawOutput(Page.Serialize());
}
/// the name of the service while the operator gave it none
constexpr KStringView s_sProgramName = "kssod";

//-----------------------------------------------------------------------------
KString& ServiceNameRef()
//-----------------------------------------------------------------------------
{
	static KString s_sServiceName { s_sProgramName };
	return s_sServiceName;
}

//-----------------------------------------------------------------------------
/// open a page: head meta + stylesheet + nav bar; returns the <main> content node
KHTMLNode BeginPage(html::Page& Page, KStringView sUser, bool bAdmin, bool bWide = false)
//-----------------------------------------------------------------------------
{
	Page.AddMeta("viewport", "width=device-width, initial-scale=1");
	Page.AddStyle(CSS);
	// applies the saved theme during head parsing (no flash) + defines the toggle
	Page.Head().Add<html::Script>(THEME_JS);

	auto Nav = Page.Body().Add<html::Element>("nav", html::Classes{"nav"});
	Nav.Add<html::Link>("/", ServiceName()).SetClass(html::Classes{"brand"});
	if (sUser.empty())
	{
		Nav.Add<html::Link>("/login", "Sign in");
	}
	else
	{
		if (bAdmin) Nav.Add<html::Link>("/admin", "Administrate");
		// whose account these actions belong to — shown right before Account/Sign out
		Nav.Add<html::Span>(html::Classes{"navuser"}).AddText(sUser);
		Nav.Add<html::Link>("/account", "Account");
		// sign-out is a POST: a link (GET) could be planted by any other site
		auto Out = Nav.Add<html::Form>("/logout/local");
		Out.SetMethod(html::Form::POST);
		Out.SetClass(html::Classes{"navform"});
		Out.Add<html::Button>("Sign out", html::Button::SUBMIT, html::Classes{"linklike"});
	}
	// dark-mode toggle (moon/sun), far right of the nav
	auto Toggle = Nav.Add<html::Element>("button", html::Classes{"themetoggle"});
	Toggle.SetAttribute("type", "button");
	Toggle.SetAttribute("onclick", "kssodToggleTheme()");
	Toggle.SetAttribute("aria-label", "Toggle dark mode");
	Toggle.SetAttribute("title", "Toggle dark mode");
	Toggle.AddRawText(SVG_MOON);
	Toggle.AddRawText(SVG_SUN);

	return Page.Body().Add<html::Element>("main", html::Classes{bWide ? "wrap wide" : "wrap"});
}

//-----------------------------------------------------------------------------
/// a point in time as the pages show it
KString FormatUTC(KUnixTime tTime)
//-----------------------------------------------------------------------------
{
	return kFormTimestamp(KUTCTime(tTime), "{:%Y-%m-%d %H:%M} UTC");
}

//-----------------------------------------------------------------------------
void Msg(KHTMLNode Parent, KStringView sText, bool bError)
//-----------------------------------------------------------------------------
{
	if (sText.empty()) return;
	Parent.Add<html::Paragraph>(html::Classes{bError ? "err" : "ok"}).AddText(sText);
}

//-----------------------------------------------------------------------------
/// a link target "<path>?<key>=<value>" with the value percent encoded - user names and
/// client ids are chosen by administrators, but they are data, not URL syntax
KString QueryLink(KStringView sPath, KStringView sKey, KStringView sValue)
//-----------------------------------------------------------------------------
{
	return kFormat("{}?{}={}", sPath, sKey, KEncode::URL(sValue));
}

//-----------------------------------------------------------------------------
/// add a link whose target is built from data: the URL is percent encoded by
/// QueryLink(), and - other than with the SetLink() default - entity encoded as
/// an attribute value
html::Link DataLink(KHTMLNode Parent, KStringView sURL, KStringView sText)
//-----------------------------------------------------------------------------
{
	auto Link = Parent.Add<html::Link>(KStringView{}, sText);
	Link.SetLink(sURL, /*bDoNotEscape=*/false);
	return Link;
}

//-----------------------------------------------------------------------------
html::Input LabeledInput(KHTMLNode Parent, KStringView sLabel, KStringView sName,
                         html::Input::INPUTTYPE eType, bool bRequired = true)
//-----------------------------------------------------------------------------
{
	auto Label = Parent.Add<html::Element>("label");
	Label.AddText(sLabel);
	auto Field = Label.Add<html::Input>(sName, "", eType);
	Field.SetRequired(bRequired);
	return Field;
}

//-----------------------------------------------------------------------------
void LabeledTextArea(KHTMLNode Parent, KStringView sLabel, KStringView sName,
                     KStringView sPlaceholder = {}, KStringView sContent = {})
//-----------------------------------------------------------------------------
{
	auto Label = Parent.Add<html::Element>("label");
	Label.AddText(sLabel);
	auto Area = Label.Add<html::Element>("textarea");
	Area.SetAttribute("name", sName);
	Area.SetAttribute("rows", "2");
	if (!sPlaceholder.empty()) Area.SetAttribute("placeholder", sPlaceholder);
	if (!sContent.empty())     Area.AddText(sContent); // repopulate on validation error
}

//-----------------------------------------------------------------------------
/// the choice of the level of a sign-in (see KSSOdSignIn), with its explanation
void SignInLevelSelect(KHTMLNode Parent, KStringView sLabel, KStringView sName, KSSOdSignIn::Level Selected)
//-----------------------------------------------------------------------------
{
	auto Label = Parent.Add<html::Element>("label");
	Label.AddText(sLabel);
	auto Select = Label.Add<html::Select>(sName);

	for (auto Level : { KSSOdSignIn::Relaxed, KSSOdSignIn::PasskeyLight, KSSOdSignIn::High })
	{
		Select.Add<html::Option>(KSSOdSignIn::GetLabel(Level), KSSOdSignIn::GetName(Level)).SetSelected(Level == Selected);
	}

	Parent.Add<html::Paragraph>(html::Classes{"help"})
	      .AddText("Relaxed: the password, with the second step of the account if it has one. "
	               "Passkey: an account that has a passkey signs in with it, its password alone is not enough. "
	               "High security: the password and a passkey - an account without a passkey has to add one first.");
}

//-----------------------------------------------------------------------------
// form-repopulation helpers: on a validation error the POST handler re-renders
// the page and passes the submitted values back in, so nothing the admin typed
// is lost. An empty Prefill (the GET case) falls back to the field defaults.
KString PrefillVal(const KJSON& Prefill, KStringView sKey, KStringView sDefault = {})
//-----------------------------------------------------------------------------
{
	return kjson::Exists(Prefill, sKey) ? kjson::GetString(Prefill, sKey) : KString(sDefault);
}

//-----------------------------------------------------------------------------
bool PrefillChecked(const KJSON& Prefill, KStringView sKey)
//-----------------------------------------------------------------------------
{
	return kjson::Exists(Prefill, sKey) && !kjson::GetStringRef(Prefill, sKey).empty();
}

//-----------------------------------------------------------------------------
/// a graphical back link (left-arrow icon + label) placed below a view's content
void BackLink(KHTMLNode Body, KStringView sURL = "/admin", KStringView sLabel = "Back")
//-----------------------------------------------------------------------------
{
	auto Link = Body.Add<html::Paragraph>(html::Classes{"back"}).Add<html::Link>(sURL);
	Link.AddRawText(SVG_BACK);
	Link.AddText(sLabel);
}
// -- pages -------------------------------------------------------------------

//-----------------------------------------------------------------------------
void SetServiceName(KStringView sName)
//-----------------------------------------------------------------------------
{
	if (!sName.empty())
	{
		ServiceNameRef() = sName;
	}
}

//-----------------------------------------------------------------------------
const KString& ServiceName()
//-----------------------------------------------------------------------------
{
	return ServiceNameRef();
}

//-----------------------------------------------------------------------------
/// public landing for anonymous visitors (signed-in users are routed to their
/// home by the "/" handler, so this only ever renders the sign-in entry point)
void RenderLanding(KRESTServer& HTTP)
//-----------------------------------------------------------------------------
{
	html::Page Page(ServiceName(), "en");
	auto Body = BeginPage(Page, /*sUser=*/{}, /*bAdmin=*/false);
	auto Card = Body.Add<html::ui::Card>(ServiceName());
	auto CB   = Card.Body();
	CB.Add<html::Paragraph>().AddText("A minimal OpenID Connect provider with SQLite-backed users, clients and sessions.");
	CB.Add<html::Link>("/login", "Sign in");
	SendPage(HTTP, Page);
}

//-----------------------------------------------------------------------------
void RenderLogin(KRESTServer& HTTP, KStringView sError, bool bShowRecovery, uint16_t iStatus, bool bPasskeyFirst,
                 KStringView sClientID, KStringView sPasswordOf, bool bNewPasskey)
//-----------------------------------------------------------------------------
{
	// with an error to show, the form has to be in sight
	if (!sError.empty() || !sPasswordOf.empty())
	{
		bPasskeyFirst = false;
	}

	// say where the user signs in, once the service has a name of its own
	KString sTitle = "Sign in";

	if (ServiceName() != s_sProgramName)
	{
		sTitle += kFormat(" to {}", ServiceName());
	}

	html::Page Page(sTitle, "en");
	auto Body = BeginPage(Page, /*sUser=*/{}, /*bAdmin=*/false);
	auto Card = Body.Add<html::ui::Card>(sTitle);
	auto CB   = Card.Body();

	if (!sClientID.empty())
	{
		// and what for: the application that sent the user here
		auto App = CB.Add<html::Paragraph>(html::Classes{"help"});
		App.AddText("to continue to ");
		App.Add<html::Strong>(sClientID);
	}

	Msg(CB, sError, true);

	if (!sPasswordOf.empty())
	{
		// the passkey is shown already, what is missing is the password of the
		// account - or the passkey is missing, and a new one starts with the password
		CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(bNewPasskey
		    ? "A passkey is needed here, and your account has none yet. Confirm your password to create one."
		    : "You signed in with your passkey. Here your password is asked for as well.");

		auto Form = CB.Add<html::Form>("/login");
		Form.SetMethod(html::Form::POST);

		auto Username = LabeledInput(Form, "Username", "username", html::Input::TEXT);
		Username.SetValue(sPasswordOf);
		Username.SetAttribute("readonly", true);
		Username.SetAttribute("autocomplete", "username");

		auto Password = LabeledInput(Form, "Password", "password", html::Input::PASSWORD);
		Password.SetAttribute("autocomplete", "current-password");
		Password.SetAutofocus(true);
		Form.Add<html::Button>(bNewPasskey ? "Continue" : "Sign in");

		SendPage(HTTP, Page, iStatus);
		return;
	}

	// a passkey signs in without a user name and a password (see PASSKEY_JS). Its
	// button stands above the form: a phone lays its offer of saved passwords over
	// what follows the input fields.
	Page.Head().Add<html::Script>(PASSKEY_JS);

	auto Passkey = CB.Add<html::Div>(html::Classes{"passkey"});
	Passkey.SetID("passkey-login");
	Passkey.Add<html::Button>("Sign in with a passkey", html::Button::BUTTON,
	                          bPasskeyFirst ? html::Classes{} : html::Classes{"secondary"})
	       .SetAttribute("onclick", "kssodPasskeyLogin()");
	Passkey.Add<html::Paragraph>(html::Classes{"err"}).SetID("passkey-msg");

	auto AddForm = [bShowRecovery, bPasskeyFirst](KHTMLNode Parent)
	{
		auto Form = Parent.Add<html::Form>("/login");
		Form.SetMethod(html::Form::POST);

		auto Username = LabeledInput(Form, "Username", "username", html::Input::TEXT);
		Username.SetID("username");
		// the browser offers the passkeys among its suggestions for this field
		Username.SetAttribute("autocomplete", "username webauthn");
		// the focus opens the keyboard of a phone, and its offer of saved passwords
		Username.SetAutofocus(!bPasskeyFirst);

		LabeledInput(Form, "Password", "password", html::Input::PASSWORD).SetAttribute("autocomplete", "current-password");
		Form.Add<html::Button>("Sign in");

		// the recovery link only appears when an email relay is configured
		if (bShowRecovery)
		{
			Parent.Add<html::Paragraph>(html::Classes{"help"}).Add<html::Link>("/forgot", "Forgot your password?");
		}
	};

	if (bPasskeyFirst)
	{
		// the page asks for the passkey at once, and opens the form when that is
		// cancelled - or the user does
		Passkey.SetAttribute("data-auto", "1");

		auto Details = CB.Add<html::Details>(html::Classes{}, "password-login");
		Details.Add<html::Summary>("Sign in with user name and password");
		AddForm(Details);
	}
	else
	{
		AddForm(CB);
	}

	SendPage(HTTP, Page, iStatus);
}

//-----------------------------------------------------------------------------
/// the second login step: prompt for the second-factor code. sMethod is "totp"
/// (authenticator app, backup codes accepted) or "email" (a code we mailed).
/// sPending ties this prompt to the already-verified password step.
void RenderTwoFactor(KRESTServer& HTTP, KStringView sPending, KStringView sMethod,
                     KStringView sMsg, bool bError, uint16_t iStatus)
//-----------------------------------------------------------------------------
{
	const bool bEmail = (sMethod == "email");

	html::Page Page("Two-step verification", "en");
	auto Body = BeginPage(Page, /*sUser=*/{}, /*bAdmin=*/false);
	auto Card = Body.Add<html::ui::Card>("Two-step verification");
	auto CB   = Card.Body();
	Msg(CB, sMsg, bError);
	CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(bEmail
	    ? "We emailed you a 6-digit code. Enter it here to finish signing in."
	    : "Enter the 6-digit code from your authenticator app. Lost your device? "
	      "Type one of your backup codes instead.");
	auto Form = CB.Add<html::Form>("/login/2fa");
	Form.SetMethod(html::Form::POST);
	Form.Add<html::Input>("pending", sPending, html::Input::HIDDEN);
	auto Field = LabeledInput(Form, bEmail ? "Email code" : "Authentication code", "code", html::Input::TEXT);
	Field.SetClass(html::Classes{"otp"}).SetAutofocus(true);
	Field.SetAttribute("inputmode", "numeric");
	Field.SetAttribute("autocomplete", "one-time-code");
	Field.SetAttribute("placeholder", "123 456");
	Form.Add<html::Button>("Verify");

	// email codes can get lost; offer a resend
	if (bEmail)
	{
		auto Resend = CB.Add<html::Form>("/login/2fa/resend");
		Resend.SetMethod(html::Form::POST);
		Resend.Add<html::Input>("pending", sPending, html::Input::HIDDEN);
		Resend.Add<html::Button>("Resend the code", html::Button::SUBMIT, html::Classes{"secondary"});
	}
	else
	{
		// without the device and without backup codes: a link by mail, or the administrator
		auto Lost = CB.Add<html::Form>("/login/2fa/lost");
		Lost.SetMethod(html::Form::POST);
		Lost.Add<html::Input>("pending", sPending, html::Input::HIDDEN);
		Lost.Add<html::Button>("No device and no backup codes", html::Button::SUBMIT, html::Classes{"secondary"});
	}
	SendPage(HTTP, Page, iStatus);
}

//-----------------------------------------------------------------------------
void RenderPasskeyStep(KRESTServer& HTTP, KStringView sPending, KStringView sClientID)
//-----------------------------------------------------------------------------
{
	html::Page Page("Confirm with your passkey", "en");
	auto Body = BeginPage(Page, /*sUser=*/{}, /*bAdmin=*/false);
	auto Card = Body.Add<html::ui::Card>("Confirm with your passkey");
	auto CB   = Card.Body();

	if (!sClientID.empty())
	{
		// what for: the application that waits for the sign-in
		auto App = CB.Add<html::Paragraph>(html::Classes{"help"});
		App.AddText("to continue to ");
		App.Add<html::Strong>(sClientID);
	}

	CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(
	    "This sign-in needs your passkey. Your browser asks for it now: for the one on this "
	    "device, or for the one on your phone, with a QR code that you scan.");

	// the message of the page script (see PASSKEY_JS), which asks for the passkey
	// at once. The button asks again.
	Page.Head().Add<html::Script>(PASSKEY_JS);
	CB.Add<html::Paragraph>(html::Classes{"err"}).SetID("passkey-msg");

	auto Passkey = CB.Add<html::Div>(html::Classes{"passkey"});
	Passkey.SetID("passkey-step");
	Passkey.SetAttribute("data-pending", sPending);
	Passkey.Add<html::Button>("Use your passkey", html::Button::BUTTON).SetAttribute("onclick", "kssodPasskeyStep()");

	// without a passkey at hand: a link by mail, or the administrator
	auto Lost = CB.Add<html::Form>("/login/2fa/passkey/lost");
	Lost.SetMethod(html::Form::POST);
	Lost.Add<html::Input>("pending", sPending, html::Input::HIDDEN);
	Lost.Add<html::Button>("I do not have my passkey", html::Button::SUBMIT, html::Classes{"secondary"});

	CB.Add<html::Paragraph>(html::Classes{"help"}).Add<html::Link>("/login", "Back to sign in");

	SendPage(HTTP, Page);
}

//-----------------------------------------------------------------------------
void RenderAccount(KRESTServer& HTTP, KStringView sUser, bool bAdmin, const KJSON& Claims,
                   KStringView sMsg, bool bError, const AccountState& St, uint16_t iStatus)
//-----------------------------------------------------------------------------
{
	KStringView sEmail = kjson::GetStringRef(Claims, "email");

	html::Page Page("Account", "en");
	auto Body = BeginPage(Page, sUser, bAdmin);
	auto Card = Body.Add<html::ui::Card>("Account");
	auto CB   = Card.Body();
	CB.Add<html::Paragraph>().AddText(kFormat("Signed in as {}", sUser));
	Msg(CB, sMsg, bError);

	// --- email address + verification ---
	CB.Add<html::Heading>(3, "Email");
	if (sEmail.empty())
	{
		CB.Add<html::Paragraph>(html::Classes{"muted"}).AddText("No email address on file.");
	}
	else
	{
		auto P = CB.Add<html::Paragraph>();
		P.Add<html::Span>().AddText(sEmail);
		P.AddText(" ");
		if (St.bEmailVerified) P.Add<html::Span>(html::Classes{"badge on"}).AddText("verified");
		else                   P.Add<html::Span>(html::Classes{"badge off"}).AddText("unverified");

		if (St.Scheduled.bSet)
		{
			auto Warn = CB.Add<html::Div>(html::Classes{"warnbox"});
			Warn.Add<html::Paragraph>().AddText(St.Scheduled.sEmail.empty()
			    ? kFormat("An administrator removes this address on {}.", FormatUTC(St.Scheduled.tWhen))
			    : kFormat("An administrator changes this address to {} on {}.", St.Scheduled.sEmail,
			              FormatUTC(St.Scheduled.tWhen)));
			Warn.Add<html::Paragraph>(html::Classes{"help"}).AddText(
			    "Password recovery mails would then go to the new address. If you did not ask for this, "
			    "cancel it and talk to your administrators.");
			auto CF = Warn.Add<html::Form>("/account/email/scheduled/cancel");
			CF.SetMethod(html::Form::POST);
			CF.Add<html::Button>("Cancel the change", html::Button::SUBMIT, html::Classes{"danger"});
		}

		if (!St.bEmailVerified && St.bSmtp)
		{
			auto F = CB.Add<html::Form>("/account/email/verify-send");
			F.SetMethod(html::Form::POST);
			F.Add<html::Button>("Send verification email", html::Button::SUBMIT, html::Classes{"secondary"});
		}
		else if (!St.bSmtp)
		{
			CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(
			    "Email features are off until the operator of this server configures an outgoing mail server.");
		}
	}

	// self-service email change — only when verification is possible (an SMTP relay
	// is configured). Changing the address sends a fresh confirmation link to it and
	// marks it unverified until confirmed; without SMTP this stays admin-only.
	if (St.bSmtp)
	{
		auto EF = CB.Add<html::Form>("/account/email");
		EF.SetMethod(html::Form::POST);
		LabeledInput(EF, sEmail.empty() ? "Add an email address" : "Change email address",
		             "email", html::Input::EMAIL, /*bRequired=*/false).SetValue(sEmail);
		// re-authentication: email is the recovery anchor, so confirm with the password
		LabeledInput(EF, "Confirm with your current password", "password", html::Input::PASSWORD);
		EF.Add<html::Paragraph>(html::Classes{"help"}).AddText(
		    "We'll send a confirmation link to the new address; your current one stays active "
		    "until you click it. A security heads-up also goes to your old address.");
		EF.Add<html::Button>(sEmail.empty() ? "Add email" : "Change email",
		                     html::Button::SUBMIT, html::Classes{"secondary"});
	}

	// --- change password ---
	CB.Add<html::Heading>(3, "Change password");
	auto Form = CB.Add<html::Form>("/account/password");
	Form.SetMethod(html::Form::POST);
	LabeledInput(Form, "Current password",     "current", html::Input::PASSWORD);
	LabeledInput(Form, "New password",         "new",     html::Input::PASSWORD);
	LabeledInput(Form, "Confirm new password", "confirm", html::Input::PASSWORD);
	Form.Add<html::Button>("Change password");

	// --- passkeys: sign in with the fingerprint, face or PIN of a device ---
	CB.Add<html::Heading>(3, "Passkeys");
	CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(St.bNeedsPasskey
	    ? "A passkey signs you in with the fingerprint, face or PIN of your device: no password, "
	      "and no code."
	    : "A passkey signs you in with the fingerprint, face or PIN of your device: no password, "
	      "and no code. Your password stays as the way back in.");

	if (!St.Passkeys.empty())
	{
		auto Table = CB.Add<html::ui::Table>(html::Classes{});
		Table.Headers({ "Name", "Added", "Last used", "" });

		for (const auto& Passkey : St.Passkeys)
		{
			auto Row  = Table.AddRow();
			auto Name = Row.Add<html::TableData>();
			Name.AddText(Passkey.sName);

			if (Passkey.Credential.bBackedUp)
			{
				// a passkey that its provider copies to the other devices of the user
				Name.AddText(" ");
				Name.Add<html::Span>(html::Classes{"badge off"}).AddText("synced");
			}

			Row.Add<html::TableData>(FormatUTC(Passkey.tCreated));
			Row.Add<html::TableData>(Passkey.tLastUsed.to_time_t() == 0 ? KString("never") : FormatUTC(Passkey.tLastUsed));

			auto F = Row.Add<html::TableData>().Add<html::Form>("/account/passkeys/delete");
			F.SetMethod(html::Form::POST);
			F.Add<html::Input>("id", KBase64Url::Encode(Passkey.Credential.sID), html::Input::HIDDEN);
			F.Add<html::Button>("Remove");
		}
	}

	if (St.bAddNeedsPasskey)
	{
		// the password alone does not get another way into the account
		CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(
		    "To add another passkey, sign out and sign in with a passkey that you have.");
	}
	else
	{
		// the page script runs the ceremony (see PASSKEY_JS), the form never posts by itself
		Page.Head().Add<html::Script>(PASSKEY_JS);

		auto F = CB.Add<html::Form>("/account");
		F.SetMethod(html::Form::POST);
		F.SetID("passkey-add");
		F.SetAttribute("onsubmit", "return kssodPasskeyAdd(this)");
		LabeledInput(F, "Name of the new passkey", "name", html::Input::TEXT, /*bRequired=*/false)
			.SetAttribute("placeholder", "e.g. MacBook");
		// a passkey is a new way into the account: confirm with the password
		LabeledInput(F, "Current password", "password", html::Input::PASSWORD);
		F.Add<html::Button>("Add a passkey", html::Button::SUBMIT, html::Classes{"secondary"});
		CB.Add<html::Paragraph>(html::Classes{"err"}).SetID("passkey-msg");
	}

	// the password alone may stop to sign in: the login then asks for a passkey as
	// its second step
	if (St.bNeedsPasskey)
	{
		CB.Add<html::Paragraph>().Add<html::Span>(html::Classes{"badge on"}).AddText("Passkey required");
		CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(
		    "Your password signs in only together with one of your passkeys. On a device without "
		    "your passkey, the browser shows a QR code for the one on your phone.");

		// weakening the account asks for the password
		auto F = CB.Add<html::Form>("/account/passkeys/require/off");
		F.SetMethod(html::Form::POST);
		LabeledInput(F, "Current password", "password", html::Input::PASSWORD);
		F.Add<html::Button>("Sign in without a passkey again", html::Button::SUBMIT, html::Classes{"danger"});
	}
	else if (KSSOdUserStore::CanRequirePasskey(St.Passkeys))
	{
		CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(
		    "You can require a passkey: your password then signs in only together with one of your "
		    "passkeys, and a password that somebody else learned does not open your account. Your "
		    "other sessions are signed out.");

		auto F = CB.Add<html::Form>("/account/passkeys/require/on");
		F.SetMethod(html::Form::POST);
		F.Add<html::Button>("Require a passkey to sign in", html::Button::SUBMIT, html::Classes{"secondary"});
	}
	else if (!St.Passkeys.empty())
	{
		CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(
		    "With a second passkey, or with one that is synced to your other devices, you can require "
		    "a passkey for every sign-in.");
	}

	// --- second factor: authenticator app (TOTP) ---
	CB.Add<html::Heading>(3, "Two-step verification");
	if (!St.bHasTotp)
	{
		CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(
		    "Protect your account with a second factor: an authenticator app "
		    "(Google Authenticator, Authy, 1Password, ...) shows a 6-digit code "
		    "that you enter right after your password.");
		auto F = CB.Add<html::Form>("/account/2fa/setup");
		F.SetMethod(html::Form::POST);
		F.Add<html::Button>("Set up an authenticator app");
	}
	else
	{
		CB.Add<html::Paragraph>().Add<html::Span>(html::Classes{"badge on"}).AddText("Authenticator app");
		CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(
		    kFormat("{} backup code{} left. Each code works once if you lose your authenticator.",
		            St.iBackupCodes, St.iBackupCodes == 1 ? "" : "s"));
		// both actions weaken or re-key the second factor: they ask for the password,
		// so a hijacked session alone cannot take them
		auto Row = CB.Add<html::Div>(html::Classes{"actions"});
		auto F1  = Row.Add<html::Form>("/account/2fa/backup");
		F1.SetMethod(html::Form::POST);
		LabeledInput(F1, "Current password", "password", html::Input::PASSWORD);
		F1.Add<html::Button>("Regenerate backup codes", html::Button::SUBMIT, html::Classes{"secondary"});
		auto F2  = Row.Add<html::Form>("/account/2fa/disable");
		F2.SetMethod(html::Form::POST);
		LabeledInput(F2, "Current password", "password", html::Input::PASSWORD);
		F2.Add<html::Button>("Turn off", html::Button::SUBMIT, html::Classes{"danger"});
	}

	// --- second factor: email one-time code (an alternative to the app) ---
	// only offered with a verified address and a configured relay; an active
	// authenticator app takes precedence at login, so we note that.
	if (St.bSmtp && St.bEmailVerified)
	{
		CB.Add<html::Heading>(3, "Email codes");
		if (!St.bEmailOtp)
		{
			CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(
			    "Prefer no app? We can email you a 6-digit code at sign-in instead.");
			auto F = CB.Add<html::Form>("/account/2fa/email/on");
			F.SetMethod(html::Form::POST);
			F.Add<html::Button>("Turn on email codes", html::Button::SUBMIT, html::Classes{"secondary"});
		}
		else
		{
			CB.Add<html::Paragraph>().Add<html::Span>(html::Classes{"badge on"}).AddText("Email codes");
			if (St.bHasTotp)
			{
				CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(
				    "Your authenticator app is used first at sign-in; email codes apply when no app is set up.");
			}
			auto F = CB.Add<html::Form>("/account/2fa/email/off");
			F.SetMethod(html::Form::POST);
			LabeledInput(F, "Current password", "password", html::Input::PASSWORD);
			F.Add<html::Button>("Turn off email codes", html::Button::SUBMIT, html::Classes{"danger"});
		}
	}

	// --- sessions: the list of this user's live SSO sessions ---
	CB.Add<html::Heading>(3, "Sessions");

	if (!St.Sessions.empty())
	{
		auto Table = CB.Add<html::ui::Table>(html::Classes{});
		Table.Headers({ "Device", "IP address", "Signed in", "Last active", "" });

		for (const auto& S : St.Sessions)
		{
			auto Row = Table.AddRow();

			// "Chrome 138 · macOS 14 · Desktop", skipping the parts we could not parse
			KString sDevice = S.sBrowser.empty() ? KString("Unknown device") : S.sBrowser;
			if (!S.sOS.empty())     sDevice += kFormat(" · {}", S.sOS);
			if (!S.sDevice.empty()) sDevice += kFormat(" · {}", S.sDevice);
			Row.Add<html::TableData>(sDevice);

			Row.Add<html::TableData>(S.sClientIP.empty() ? KStringView("—") : KStringView(S.sClientIP));
			Row.Add<html::TableData>(S.sSignedIn);
			Row.Add<html::TableData>(S.sLastActive);

			auto Action = Row.Add<html::TableData>();
			if (S.bCurrent)
			{
				// the current session is identified, not revocable from here -
				// use the normal sign-out (or "sign out everywhere") for it
				Action.Add<html::Span>(html::Classes{"badge on"}).AddText("This device");
			}
			else
			{
				auto F = Action.Add<html::Form>("/account/sessions/close");
				F.SetMethod(html::Form::POST);
				F.Add<html::Input>("id", S.sRevokeID, html::Input::HIDDEN);
				F.Add<html::Button>("Sign out", html::Button::SUBMIT, html::Classes{"secondary"});
			}
		}
	}

	// --- sessions: sign out of every browser ---
	CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(
	    "Signed in on a shared or someone else's computer? This ends your single sign-on "
	    "session in every browser, so no app can sign you in silently again. Apps you are "
	    "already signed in to ask for a new sign-in when they next check with this provider, "
	    "within minutes.");
	{
		auto F = CB.Add<html::Form>("/account/sessions/close-all");
		F.SetMethod(html::Form::POST);
		F.Add<html::Button>("Sign out everywhere", html::Button::SUBMIT, html::Classes{"danger"});
	}

	SendPage(HTTP, Page, iStatus);
}

//-----------------------------------------------------------------------------
/// a small standalone result page (used for verify/reset outcomes and the like)
void RenderInfo(KRESTServer& HTTP, KStringView sTitle, KStringView sMessage,
                KStringView sLinkURL, KStringView sLinkText, uint16_t iStatus)
//-----------------------------------------------------------------------------
{
	html::Page Page(KString(sTitle), "en");
	auto Body = BeginPage(Page, /*sUser=*/{}, /*bAdmin=*/false);
	auto Card = Body.Add<html::ui::Card>(sTitle);
	auto CB   = Card.Body();
	CB.Add<html::Paragraph>().AddText(sMessage);
	if (!sLinkURL.empty()) CB.Add<html::Paragraph>().Add<html::Link>(sLinkURL, sLinkText);
	SendPage(HTTP, Page, iStatus);
}

//-----------------------------------------------------------------------------
void RenderLogoutConfirm(KRESTServer& HTTP, KStringView sUser, bool bAdmin,
                         KStringView sClientID, KStringView sPostLogout, KStringView sState)
//-----------------------------------------------------------------------------
{
	html::Page Page("Sign out", "en");
	auto Body = BeginPage(Page, sUser, bAdmin);
	auto Card = Body.Add<html::ui::Card>("Sign out?");
	auto CB   = Card.Body();
	CB.Add<html::Paragraph>().AddText(kFormat(
	    "This ends the single sign-on session of {} in this browser. Apps you are already "
	    "signed in to stay open until they next check with this provider.", sUser));
	// a request that came from a relying party (client_id and friends present) posts
	// back to the end session endpoint, which then returns the user to that app;
	// the OP's own sign-out ends here and stays here
	bool bFromClient = !sClientID.empty() || !sPostLogout.empty();
	auto F = CB.Add<html::Form>(bFromClient ? "/logout" : "/logout/local");
	F.SetMethod(html::Form::POST);
	if (!sClientID.empty())   F.Add<html::Input>("client_id",                sClientID,   html::Input::HIDDEN);
	if (!sPostLogout.empty()) F.Add<html::Input>("post_logout_redirect_uri", sPostLogout, html::Input::HIDDEN);
	if (!sState.empty())      F.Add<html::Input>("state",                    sState,      html::Input::HIDDEN);
	F.Add<html::Button>("Sign out", html::Button::SUBMIT, html::Classes{"danger"});
	BackLink(CB, "/", "Cancel");
	SendPage(HTTP, Page, 200);
}

//-----------------------------------------------------------------------------
void RenderNoAccess(KRESTServer& HTTP, KStringView sUser, KStringView sClientID)
//-----------------------------------------------------------------------------
{
	html::Page Page("No access", "en");
	auto Body = BeginPage(Page, sUser, /*bAdmin=*/false);
	auto Card = Body.Add<html::ui::Card>("No access");
	auto CB   = Card.Body();

	KString sApp = sClientID.empty() ? KString("this application")
	                                 : kFormat("\"{}\"", sClientID);
	CB.Add<html::Paragraph>().AddText(
	    kFormat("You are signed in as {}, who is not allowed to use {}.", sUser, sApp));
	CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(
	    "Sign in with a different account that has access, or go back to the app.");

	auto Actions = CB.Add<html::Div>(html::Classes{"actions"});
	// primary: switch account — ends this session and returns to the login screen
	// with the original request preserved, so the next sign-in resumes it
	auto Switch = Actions.Add<html::Form>("/no-access/switch");
	Switch.SetMethod(html::Form::POST);
	Switch.Add<html::Button>("Sign in as a different user");
	// secondary: give up — hand error=access_denied back to the app
	auto Back = Actions.Add<html::Form>("/no-access/decline");
	Back.SetMethod(html::Form::POST);
	Back.Add<html::Button>("Back to the app", html::Button::SUBMIT, html::Classes{"secondary"});

	SendPage(HTTP, Page, 403);
}

//-----------------------------------------------------------------------------
/// "forgot password" entry: ask for the address to send a reset link to
void RenderForgot(KRESTServer& HTTP, KStringView sMsg, bool bError, uint16_t iStatus)
//-----------------------------------------------------------------------------
{
	html::Page Page("Reset your password", "en");
	auto Body = BeginPage(Page, /*sUser=*/{}, /*bAdmin=*/false);
	auto Card = Body.Add<html::ui::Card>("Reset your password");
	auto CB   = Card.Body();
	Msg(CB, sMsg, bError);
	CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(
	    "Enter the email address on your account and we will send you a reset link.");
	auto Form = CB.Add<html::Form>("/forgot");
	Form.SetMethod(html::Form::POST);
	LabeledInput(Form, "Email", "email", html::Input::EMAIL).SetAutofocus(true);
	Form.Add<html::Button>("Send reset link");
	BackLink(CB, "/login", "Back to sign in");
	SendPage(HTTP, Page, iStatus);
}

//-----------------------------------------------------------------------------
/// set a new password after following a recovery link; sToken is carried through
void RenderReset(KRESTServer& HTTP, KStringView sToken, KStringView sError, uint16_t iStatus)
//-----------------------------------------------------------------------------
{
	html::Page Page("Choose a new password", "en");
	auto Body = BeginPage(Page, /*sUser=*/{}, /*bAdmin=*/false);
	auto Card = Body.Add<html::ui::Card>("Choose a new password");
	auto CB   = Card.Body();
	Msg(CB, sError, true);
	auto Form = CB.Add<html::Form>("/reset");
	Form.SetMethod(html::Form::POST);
	Form.Add<html::Input>("token", sToken, html::Input::HIDDEN);
	LabeledInput(Form, "New password",         "new",     html::Input::PASSWORD).SetAutofocus(true);
	LabeledInput(Form, "Confirm new password", "confirm", html::Input::PASSWORD);
	Form.Add<html::Button>("Set new password");
	SendPage(HTTP, Page, iStatus);
}

//-----------------------------------------------------------------------------
void RenderSetup(KRESTServer& HTTP, KStringView sToken, KStringView sUsername, KStringView sEmail,
                 bool bConfirmEmail, KStringView sError, uint16_t iStatus)
//-----------------------------------------------------------------------------
{
	html::Page Page("Set up your account", "en");
	auto Body = BeginPage(Page, /*sUser=*/{}, /*bAdmin=*/false);
	auto Card = Body.Add<html::ui::Card>("Set up your account");
	auto CB   = Card.Body();
	CB.Add<html::Paragraph>().AddText(kFormat("Choose the password for your account {}.", sUsername));
	Msg(CB, sError, true);

	auto Form = CB.Add<html::Form>("/setup");
	Form.SetMethod(html::Form::POST);
	Form.Add<html::Input>("token", sToken, html::Input::HIDDEN);

	if (!sEmail.empty())
	{
		if (bConfirmEmail)
		{
			// the administrator entered the address, nobody has proven it yet
			auto Label = Form.Add<html::Element>("label");
			Label.Add<html::Input>("email_ok", "1", html::Input::CHECKBOX);
			Label.AddText(kFormat("{} is my email address", sEmail));
			Form.Add<html::Paragraph>(html::Classes{"help"}).AddText(
			    "Password recovery mails go to this address. If it is not yours, leave the box "
			    "unchecked and tell your administrator.");
		}
		else
		{
			Form.Add<html::Paragraph>().AddText(kFormat("Your email address: {}", sEmail));
		}
	}

	LabeledInput(Form, "New password",         "new",     html::Input::PASSWORD).SetAutofocus(true);
	LabeledInput(Form, "Confirm new password", "confirm", html::Input::PASSWORD);
	Form.Add<html::Button>("Set password");
	SendPage(HTTP, Page, iStatus);
}

//-----------------------------------------------------------------------------
void RenderEmailVerify(KRESTServer& HTTP, KStringView sToken, KStringView sUsername,
                       KStringView sAddress, bool bNewAddress)
//-----------------------------------------------------------------------------
{
	html::Page Page("Confirm your email address", "en");
	auto Body = BeginPage(Page, /*sUser=*/{}, /*bAdmin=*/false);
	auto Card = Body.Add<html::ui::Card>("Confirm your email address");
	auto CB   = Card.Body();
	CB.Add<html::Paragraph>().AddText(bNewAddress
	    ? kFormat("Confirm {} as the new email address of the account {}. Until you do, the account "
	              "keeps its current address.", sAddress, sUsername)
	    : kFormat("Confirm {} as the email address of the account {}.", sAddress, sUsername));

	// a form and not the link itself: mail scanners open links, they do not submit forms
	auto Form = CB.Add<html::Form>("/verify-email");
	Form.SetMethod(html::Form::POST);
	Form.Add<html::Input>("token", sToken, html::Input::HIDDEN);
	Form.Add<html::Button>("Confirm the address");
	SendPage(HTTP, Page);
}

//-----------------------------------------------------------------------------
void RenderEmailUndo(KRESTServer& HTTP, KStringView sToken, KStringView sUsername, KStringView sOldEmail,
                     KStringView sCurrentEmail, KStringView sPendingEmail, bool bForcePassword)
//-----------------------------------------------------------------------------
{
	html::Page Page("Undo the address change", "en");
	auto Body = BeginPage(Page, /*sUser=*/{}, /*bAdmin=*/false);
	auto Card = Body.Add<html::ui::Card>("Undo the address change");
	auto CB   = Card.Body();

	if (sCurrentEmail == sOldEmail)
	{
		CB.Add<html::Paragraph>().AddText(sPendingEmail.empty()
		    ? kFormat("A change of the email address of the account {} was requested.", sUsername)
		    : kFormat("A change of the email address of the account {} to {} was requested.", sUsername, sPendingEmail));
		CB.Add<html::Paragraph>().AddText(
		    "Undoing it cancels the change and signs the account out everywhere.");
	}
	else
	{
		CB.Add<html::Paragraph>().AddText(kFormat(
		    "The email address of the account {} was changed from {} to {}.", sUsername, sOldEmail, sCurrentEmail));
		CB.Add<html::Paragraph>().AddText(bForcePassword
		    ? kFormat("Undoing it restores {}, signs the account out everywhere and asks you for a new password.", sOldEmail)
		    : kFormat("Undoing it restores {} and signs the account out everywhere.", sOldEmail));
	}

	// a form and not the link itself: mail scanners open links, they do not submit forms
	auto Form = CB.Add<html::Form>("/undo-email-change");
	Form.SetMethod(html::Form::POST);
	Form.Add<html::Input>("token", sToken, html::Input::HIDDEN);
	Form.Add<html::Button>("Undo the change", html::Button::SUBMIT, html::Classes{"danger"});
	SendPage(HTTP, Page);
}

//-----------------------------------------------------------------------------
void RenderEmailCancel(KRESTServer& HTTP, KStringView sToken, KStringView sUsername,
                       const KSSOdUserStore::ScheduledEmail& Scheduled)
//-----------------------------------------------------------------------------
{
	html::Page Page("Cancel the address change", "en");
	auto Body = BeginPage(Page, /*sUser=*/{}, /*bAdmin=*/false);
	auto Card = Body.Add<html::ui::Card>("Cancel the address change");
	auto CB   = Card.Body();
	CB.Add<html::Paragraph>().AddText(Scheduled.sEmail.empty()
	    ? kFormat("An administrator removes the email address of the account {} on {}.",
	              sUsername, FormatUTC(Scheduled.tWhen))
	    : kFormat("An administrator changes the email address of the account {} to {} on {}.",
	              sUsername, Scheduled.sEmail, FormatUTC(Scheduled.tWhen)));
	CB.Add<html::Paragraph>().AddText(
	    "From then on, password recovery mails would go to the new address. If you did not ask for "
	    "this, cancel it and talk to your administrators.");

	// a form and not the link itself: mail scanners open links, they do not submit forms
	auto Form = CB.Add<html::Form>("/email/cancel");
	Form.SetMethod(html::Form::POST);
	Form.Add<html::Input>("token", sToken, html::Input::HIDDEN);
	Form.Add<html::Button>("Cancel the change", html::Button::SUBMIT, html::Classes{"danger"});
	SendPage(HTTP, Page);
}

//-----------------------------------------------------------------------------
void RenderTotpReset(KRESTServer& HTTP, KStringView sToken, KStringView sUsername,
                     KStringView sError, uint16_t iStatus)
//-----------------------------------------------------------------------------
{
	html::Page Page("Remove two-step verification", "en");
	auto Body = BeginPage(Page, /*sUser=*/{}, /*bAdmin=*/false);
	auto Card = Body.Add<html::ui::Card>("Remove two-step verification");
	auto CB   = Card.Body();
	CB.Add<html::Paragraph>().AddText(kFormat(
	    "This removes the authenticator app and the backup codes of the account {}. Afterwards "
	    "the password alone signs in, until you set up two-step verification again.", sUsername));
	Msg(CB, sError, true);

	// a form and not the link itself: mail scanners open links, they do not submit forms
	auto Form = CB.Add<html::Form>("/totp-reset");
	Form.SetMethod(html::Form::POST);
	Form.Add<html::Input>("token", sToken, html::Input::HIDDEN);
	LabeledInput(Form, "Your password", "password", html::Input::PASSWORD).SetAutofocus(true);
	Form.Add<html::Button>("Remove two-step verification", html::Button::SUBMIT, html::Classes{"danger"});
	SendPage(HTTP, Page, iStatus);
}

//-----------------------------------------------------------------------------
void RenderPasskeyNew(KRESTServer& HTTP, KStringView sPending, KStringView sClientID, bool bOptional, bool bByMail)
//-----------------------------------------------------------------------------
{
	html::Page Page("Create a passkey", "en");
	auto Body = BeginPage(Page, /*sUser=*/{}, /*bAdmin=*/false);
	auto Card = Body.Add<html::ui::Card>("Create a passkey");
	auto CB   = Card.Body();

	if (!sClientID.empty())
	{
		// what for: the application that waits for the sign-in
		auto App = CB.Add<html::Paragraph>(html::Classes{"help"});
		App.AddText("to continue to ");
		App.Add<html::Strong>(sClientID);
	}

	CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(bOptional
	    ? "A passkey signs you in with the fingerprint, face or PIN of your device: no password, and "
	      "no code. You can create one now, or go on without."
	    : "A passkey is needed here, and your account has none yet. Create it now: on this device, "
	      "or on your phone, with a QR code that you scan.");

	if (bByMail)
	{
		// the passkey takes more than the password that the user just typed
		CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(
		    "For your first passkey we send a link to the email address of your account. Open it "
		    "on the device that shall hold the passkey.");

		auto Send = CB.Add<html::Form>("/login/passkey/new/skip");
		Send.SetMethod(html::Form::POST);
		Send.Add<html::Input>("pending", sPending, html::Input::HIDDEN);
		Send.Add<html::Input>("mail", "1", html::Input::HIDDEN);
		Send.Add<html::Button>("Send me the link");
	}
	else
	{
		// the page script runs the ceremony (see PASSKEY_JS), the form never posts by itself
		Page.Head().Add<html::Script>(PASSKEY_JS);
		CB.Add<html::Paragraph>(html::Classes{"err"}).SetID("passkey-msg");

		auto F = CB.Add<html::Form>("/login");
		F.SetMethod(html::Form::POST);
		F.SetID("passkey-new");
		F.SetAttribute("onsubmit", "return kssodPasskeyNew(this)");
		F.Add<html::Input>("pending", sPending, html::Input::HIDDEN);
		LabeledInput(F, "Name of the passkey", "name", html::Input::TEXT, /*bRequired=*/false)
			.SetAttribute("placeholder", "e.g. MacBook");
		F.Add<html::Button>("Create the passkey");
	}

	if (bOptional)
	{
		auto Skip = CB.Add<html::Form>("/login/passkey/new/skip");
		Skip.SetMethod(html::Form::POST);
		Skip.Add<html::Input>("pending", sPending, html::Input::HIDDEN);
		Skip.Add<html::Button>("Not now", html::Button::SUBMIT, html::Classes{"secondary"});
	}

	CB.Add<html::Paragraph>(html::Classes{"help"}).Add<html::Link>("/login", "Back to sign in");

	SendPage(HTTP, Page);
}

//-----------------------------------------------------------------------------
void RenderPasskeySetup(KRESTServer& HTTP, KStringView sToken, KStringView sUsername, bool bFirst)
//-----------------------------------------------------------------------------
{
	html::Page Page("Create a passkey", "en");
	auto Body = BeginPage(Page, /*sUser=*/{}, /*bAdmin=*/false);
	auto Card = Body.Add<html::ui::Card>("Create a passkey");
	auto CB   = Card.Body();

	CB.Add<html::Paragraph>().AddText(bFirst
	    ? kFormat("This creates the first passkey of the account {}, on this device or on your phone. "
	              "Afterwards you sign in with it.", sUsername)
	    : kFormat("This creates a new passkey for the account {}, on this device or on your phone. "
	              "Afterwards you sign in with it, and can remove the passkey that you lost on your "
	              "account page.", sUsername));

	// the page script runs the ceremony (see PASSKEY_JS), the form never posts by itself
	Page.Head().Add<html::Script>(PASSKEY_JS);
	CB.Add<html::Paragraph>(html::Classes{"err"}).SetID("passkey-msg");

	auto F = CB.Add<html::Form>("/passkey-setup");
	F.SetMethod(html::Form::POST);
	F.SetID("passkey-new");
	F.SetAttribute("onsubmit", "return kssodPasskeySetup(this)");
	F.Add<html::Input>("token", sToken, html::Input::HIDDEN);
	LabeledInput(F, "Name of the passkey", "name", html::Input::TEXT, /*bRequired=*/false)
		.SetAttribute("placeholder", "e.g. MacBook");
	LabeledInput(F, "Your password", "password", html::Input::PASSWORD).SetAutofocus(true);
	F.Add<html::Button>("Create the passkey");

	SendPage(HTTP, Page);
}

//-----------------------------------------------------------------------------
void RenderPasskeyReset(KRESTServer& HTTP, KStringView sToken, KStringView sUsername,
                        KStringView sError, uint16_t iStatus)
//-----------------------------------------------------------------------------
{
	html::Page Page("Sign in without a passkey", "en");
	auto Body = BeginPage(Page, /*sUser=*/{}, /*bAdmin=*/false);
	auto Card = Body.Add<html::ui::Card>("Sign in without a passkey");
	auto CB   = Card.Body();

	CB.Add<html::Paragraph>().AddText(kFormat(
	    "The account {} signs in only with a passkey. This turns that off: afterwards the password "
	    "signs in, with the other second steps of the account. The passkeys stay.", sUsername));
	Msg(CB, sError, true);

	// a form and not the link itself: mail scanners open links, they do not submit forms
	auto Form = CB.Add<html::Form>("/passkey-reset");
	Form.SetMethod(html::Form::POST);
	Form.Add<html::Input>("token", sToken, html::Input::HIDDEN);
	LabeledInput(Form, "Your password", "password", html::Input::PASSWORD).SetAutofocus(true);
	Form.Add<html::Button>("Sign in without a passkey", html::Button::SUBMIT, html::Classes{"danger"});

	SendPage(HTTP, Page, iStatus);
}

//-----------------------------------------------------------------------------
/// the enrolment page: show the new secret (otpauth link + bare key) and ask the
/// user to type a code to confirm their app is set up before we enable 2FA.
/// sSecret is only displayed - the /account/2fa/enable handler uses the copy it
/// kept on the server, the browser does not get to choose the secret.
void Render2FASetup(KRESTServer& HTTP, KStringView sUser, bool bAdmin,
                    KStringView sSecret, KStringView sError, uint16_t iStatus)
//-----------------------------------------------------------------------------
{
	html::Page Page("Set up two-step verification", "en");
	auto Body = BeginPage(Page, sUser, bAdmin);
	auto Card = Body.Add<html::ui::Card>("Set up two-step verification");
	auto CB   = Card.Body();
	Msg(CB, sError, true);
	CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(
	    "Point your phone's camera at this code - or scan it from your authenticator "
	    "app (Google Authenticator, Authy, 1Password, ...):");
	// inline SVG QR of the otpauth:// URI - no external service, no image file
	// the authenticator app files the secret under the name of the service
	KString sURI = KTOTP(KString(sSecret)).URI(ServiceName(), sUser);
	KQRCode  QR(sURI, KQRCode::ECC::Medium);
	if (!QR.empty())
	{
		CB.Add<html::Div>(html::Classes{"qr"}).AddRawText(QR.ToSVG());
	}
	CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(
	    "Can't scan it? Add the account by hand with this key:");
	CB.Add<html::Div>(html::Classes{"keybox"}).AddText(sSecret);
	CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(
	    "Then enter the 6-digit code the app shows, to confirm it works:");
	auto Form = CB.Add<html::Form>("/account/2fa/enable");
	Form.SetMethod(html::Form::POST);
	auto Field = LabeledInput(Form, "Authentication code", "code", html::Input::TEXT);
	Field.SetClass(html::Classes{"otp"}).SetAutofocus(true);
	Field.SetAttribute("inputmode", "numeric");
	Field.SetAttribute("autocomplete", "one-time-code");
	Field.SetAttribute("placeholder", "123 456");
	Form.Add<html::Button>("Turn on two-step verification");
	BackLink(CB, "/account", "Cancel");
	SendPage(HTTP, Page, iStatus);
}

//-----------------------------------------------------------------------------
/// show freshly generated backup codes exactly once (they are stored hashed, so
/// this is the only time the plaintext is visible)
void RenderBackupCodes(KRESTServer& HTTP, KStringView sUser, bool bAdmin,
                       const std::vector<KString>& Codes)
//-----------------------------------------------------------------------------
{
	html::Page Page("Your backup codes", "en");
	auto Body = BeginPage(Page, sUser, bAdmin);
	auto Card = Body.Add<html::ui::Card>("Your backup codes");
	auto CB   = Card.Body();
	auto Warn = CB.Add<html::Div>(html::Classes{"warnbox"});
	Warn.Add<html::Paragraph>().AddRawText(
	    "<strong>Save these codes now.</strong> Each one works a single time if you "
	    "lose access to your authenticator. They will not be shown again.");
	auto Grid = CB.Add<html::Div>(html::Classes{"codes"});
	for (const auto& sCode : Codes)
	{
		Grid.Add<html::Div>().AddText(sCode);
	}
	BackLink(CB, "/account", "Done");
	SendPage(HTTP, Page);
}

//-----------------------------------------------------------------------------
void RenderAdminHome(KRESTServer& HTTP, KStringView sUser)
//-----------------------------------------------------------------------------
{
	html::Page Page("Administration", "en");
	auto Body = BeginPage(Page, sUser, /*bAdmin=*/true);
	auto Card = Body.Add<html::ui::Card>("Administration");
	auto CB   = Card.Body();
	auto Tiles = CB.Add<html::Div>(html::Classes{"tiles"});
	{
		auto T = Tiles.Add<html::Link>("/admin/users");
		T.SetClass(html::Classes{"tile"});
		T.Add<html::Div>(html::Classes{"tile-icon"}).AddRawText(SVG_USERS);
		T.Add<html::Div>(html::Classes{"tile-sub"}).AddText("Users");
	}
	{
		auto T = Tiles.Add<html::Link>("/admin/clients");
		T.SetClass(html::Classes{"tile"});
		T.Add<html::Div>(html::Classes{"tile-icon"}).AddRawText(SVG_APPS);
		T.Add<html::Div>(html::Classes{"tile-sub"}).AddText("Apps");
	}
	{
		auto T = Tiles.Add<html::Link>("/admin/access");
		T.SetClass(html::Classes{"tile"});
		T.Add<html::Div>(html::Classes{"tile-icon"}).AddRawText(SVG_ACCESS);
		T.Add<html::Div>(html::Classes{"tile-sub"}).AddText("Roles");
	}
	{
		auto T = Tiles.Add<html::Link>("/admin/settings");
		T.SetClass(html::Classes{"tile"});
		T.Add<html::Div>(html::Classes{"tile-icon"}).AddRawText(SVG_MAIL);
		T.Add<html::Div>(html::Classes{"tile-sub"}).AddText("Email");
	}
	{
		auto T = Tiles.Add<html::Link>("/admin/audit");
		T.SetClass(html::Classes{"tile"});
		T.Add<html::Div>(html::Classes{"tile-icon"}).AddRawText(SVG_AUDIT);
		T.Add<html::Div>(html::Classes{"tile-sub"}).AddText("Audit");
	}
	SendPage(HTTP, Page);
}

//-----------------------------------------------------------------------------
/// admin: the audit trail, newest first, with a filter form that round-trips
/// through the query string (so a filtered view is a plain bookmarkable GET).
void RenderAudit(KRESTServer& HTTP, KStringView sAdmin, const KSSOdAuditStore::Filter& F,
                 const std::vector<KSSOdAuditStore::Entry>& Rows, std::size_t iTotal,
                 const std::vector<KString>& Events)
//-----------------------------------------------------------------------------
{
	html::Page Page("Audit", "en");
	auto Body = BeginPage(Page, sAdmin, /*bAdmin=*/true, /*bWide=*/true);

	// -- filter --
	auto FCard = Body.Add<html::ui::Card>("Audit trail");
	auto FB    = FCard.Body();
	auto Form  = FB.Add<html::Form>("/admin/audit");
	Form.SetMethod(html::Form::GET);
	Form.SetClass(html::Classes{"filter"});

	// text criteria round-trip with their negation prefix, so the form shows what
	// is in effect ("!alice") and the pager links reproduce it
	auto Prefixed = [](bool bNot, const KString& sValue) { return bNot ? "!" + sValue : sValue; };
	KString sText    = Prefixed(F.bNotText,    F.sText);
	KString sOutcome = Prefixed(F.bNotOutcome, F.sOutcome);
	KString sUser    = Prefixed(F.bNotUser,    F.sUser);
	KString sIP      = Prefixed(F.bNotIP,      F.sIP);

	LabeledInput(Form, "Search",  "q",    html::Input::SEARCH, /*bRequired=*/false)
		.SetValue(sText).SetPlaceholder("user, client, ip, details …");
	{
		// the dropdown cannot carry a '!' - a "not" box in its header line inverts it.
		// (Not a <label> around the select: a label containing a checkbox would send
		// clicks on the title to the box. The select gets its name via aria-label.)
		auto Field = Form.Add<html::Div>(html::Classes{"field"});
		auto Head  = Field.Add<html::Div>(html::Classes{"fieldhead"});
		Head.Add<html::Span>().AddText("Event");
		auto Neg = Head.Add<html::Element>("label", html::Classes{"neg"});
		Neg.Add<html::Input>("event_not", "1", html::Input::CHECKBOX).SetChecked(F.bNotEvent);
		Neg.AddText("not");
		auto Sel = Field.Add<html::Select>("event");
		Sel.SetAttribute("aria-label", "Event");
		// an <option> without a value attribute submits its text - "any" must carry
		// an explicit empty value (SetValue() skips empty strings)
		Sel.Add<html::Option>("any").SetAttribute("value", "").SetSelected(F.sEvent.empty());
		for (const auto& sEvent : Events)
		{
			Sel.Add<html::Option>(sEvent, sEvent).SetSelected(sEvent == F.sEvent);
		}
	}
	LabeledInput(Form, "Outcome", "outcome", html::Input::TEXT, /*bRequired=*/false)
		.SetValue(sOutcome).SetPlaceholder("ok, !ok, denied …");
	LabeledInput(Form, "User",    "user",    html::Input::TEXT, /*bRequired=*/false)
		.SetValue(sUser).SetPlaceholder("actor or subject, !name");
	LabeledInput(Form, "IP",      "ip",      html::Input::TEXT, /*bRequired=*/false).SetValue(sIP).SetPlaceholder("!203.0.113.9");
	LabeledInput(Form, "From",    "since",   html::Input::DATE, /*bRequired=*/false).SetValue(F.sSince.Left(10));
	LabeledInput(Form, "To",      "until",   html::Input::DATE, /*bRequired=*/false).SetValue(F.sUntil.Left(10));
	Form.Add<html::Input>("limit", KString::to_string(F.iLimit), html::Input::HIDDEN);
	auto Actions = Form.Add<html::Div>(html::Classes{"filter-actions"});
	Actions.Add<html::Button>("Filter");
	Actions.Add<html::Link>("/admin/audit", "Reset").SetClass(html::Classes{"btn"});
	FB.Add<html::Paragraph>(html::Classes{"muted"})
	  .AddText("Prefix a value with ! to exclude it - \"!alice\" lists everything not done by or to alice.");

	// -- results --
	auto Card = Body.Add<html::ui::Card>(iTotal == 1 ? KString("1 event")
	                                                   : kFormat("{} events", iTotal));
	auto CB   = Card.Body();

	if (Rows.empty())
	{
		CB.Add<html::Paragraph>(html::Classes{"muted"}).AddText("Nothing matches this filter.");
	}
	else
	{
		auto Table = CB.Add<html::ui::Table>(html::Classes{"audit"});
		Table.Headers({ "Time (UTC)", "Event", "Outcome", "Actor", "Subject", "IP", "Details" });

		for (const auto& E : Rows)
		{
			auto Row = Table.AddRow();
			Row.Add<html::TableData>(E.sTime);
			Row.Add<html::TableData>(E.sEvent);
			// failures stand out: anything that is not "ok" is shown in the error colour
			Row.Add<html::TableData>(E.sOutcome)
			   .SetClass(html::Classes{(E.sOutcome == "ok" || E.sOutcome.empty()) ? "ok" : "err"});
			Row.Add<html::TableData>(E.sActor.empty()   ? KStringView("—") : KStringView(E.sActor));
			Row.Add<html::TableData>(E.sSubject.empty() ? KStringView("—") : KStringView(E.sSubject));
			// the IP cell carries the user agent as a tooltip - useful, but not worth a column
			Row.Add<html::TableData>(E.sIP.empty() ? KStringView("—") : KStringView(E.sIP))
			   .SetAttribute("title", E.sUA);
			// details: "key=value" pairs, readable without being JSON
			KString sDetails;
			KJSON   j = kjson::Parse(E.sDetails);
			if (j.is_object())
			{
				for (auto it = j.begin(); it != j.end(); ++it)
				{
					if (!sDetails.empty()) sDetails += "  ";
					sDetails += it.key();
					sDetails += '=';
					sDetails += kjson::Print(it.value()); // strings unquoted, everything else as JSON
				}
			}
			Row.Add<html::TableData>(sDetails).SetClass(html::Classes{"muted"});
		}

		// -- pager: prev/next keep the filter, only the offset moves --
		auto Pager = CB.Add<html::Paragraph>(html::Classes{"pager"});
		auto PageLink = [&](std::size_t iOffset, KStringView sLabel)
		{
			KString sURL = kFormat("/admin/audit?q={}&event={}&event_not={}&outcome={}&user={}&ip={}&since={}&until={}&limit={}&offset={}",
			                       KEncode::URL(sText), KEncode::URL(F.sEvent), F.bNotEvent ? "1" : "", KEncode::URL(sOutcome),
			                       KEncode::URL(sUser), KEncode::URL(sIP), KEncode::URL(F.sSince),
			                       KEncode::URL(F.sUntil), F.iLimit, iOffset);
			DataLink(Pager, sURL, sLabel).SetClass(html::Classes{"btn"});
		};
		if (F.iOffset > 0)
		{
			PageLink(F.iOffset >= F.iLimit ? F.iOffset - F.iLimit : 0, "← Newer");
		}
		Pager.Add<html::Span>(html::Classes{"muted"})
		     .AddText(kFormat(" {}–{} of {} ", F.iOffset + 1, std::min(F.iOffset + Rows.size(), iTotal), iTotal));
		if (F.iOffset + Rows.size() < iTotal)
		{
			PageLink(F.iOffset + F.iLimit, "Older →");
		}
	}

	BackLink(Body);
	SendPage(HTTP, Page);
}

//-----------------------------------------------------------------------------
/// admin: the outgoing-mail relay, read-only because the operator sets it in the
/// settings file, then the security policy and the alert settings. With no relay
/// set, every email feature stays off. sMsg reports the result of an action.
void RenderSettings(KRESTServer& HTTP, KStringView sUser, const KSSOdSettingsStore::Smtp& Smtp,
                    KStringView sSettingsFile, const KSSOdSettingsStore::Alerts& Alerts,
                    KStringView sMsg, bool bError, bool bForcePwOnRevert, KSSOdSignIn::Level OwnLevel, uint16_t iStatus)
//-----------------------------------------------------------------------------
{
	html::Page Page("Email settings", "en");
	auto Body = BeginPage(Page, sUser, /*bAdmin=*/true);
	auto Card = Body.Add<html::ui::Card>("Email (SMTP)");
	auto CB   = Card.Body();

	auto Status = CB.Add<html::Paragraph>();
	if (Smtp.IsConfigured()) Status.Add<html::Span>(html::Classes{"badge on"}).AddText("Configured");
	else                     Status.Add<html::Span>(html::Classes{"badge off"}).AddText("Not configured");
	CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(kFormat(
	    "Outgoing mail enables address verification, password recovery and email sign-in codes. "
	    "The operator of this server sets the relay in the settings file {}, and a change takes "
	    "effect when kssod restarts. These pages only show it, because whoever controls the relay "
	    "can read every password recovery mail.", sSettingsFile));

	Msg(CB, sMsg, bError);

	if (!Smtp.IsConfigured())
	{
		CB.Add<html::Paragraph>().AddText("To turn mail on, the operator writes the settings file like this "
		                                  "and restarts kssod:");
		CB.Add<html::Preformatted>(html::Classes{"mono"}).AddText(
		    "{\n"
		    "\t\"smtp\": {\n"
		    "\t\t\"url\":       \"smtps://mail.example.com:465\",\n"
		    "\t\t\"user\":      \"kssod\",\n"
		    "\t\t\"password\":  \"the relay password\",\n"
		    "\t\t\"from\":      \"kssod@example.com\",\n"
		    "\t\t\"from_name\": \"kssod\"\n"
		    "\t}\n"
		    "}");
		CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(
		    "Use smtp:// for STARTTLS (often port 587) or smtps:// for implicit TLS (port 465).");
	}
	else
	{
		// the password stays with the operator, the page only says whether there is one
		auto Table = CB.Add<html::ui::Table>(html::Classes{});
		Table.Headers({ "Setting", "Value" });
		auto Row = [&Table](KStringView sName, KStringView sValue)
		{
			auto R = Table.AddRow();
			R.Add<html::TableData>(sName);
			R.Add<html::TableData>(sValue.empty() ? KStringView("-") : sValue, html::Classes{"mono"});
		};
		Row("Relay URL",    Smtp.sURL);
		Row("Username",     Smtp.sUser);
		Row("Password",     Smtp.sPass.empty() ? "not set" : "set");
		Row("From address", Smtp.sFrom);
		Row("From name",    Smtp.sFromName);

		CB.Add<html::Heading>(3, "Send a test email");
		auto TF = CB.Add<html::Form>("/admin/settings/test");
		TF.SetMethod(html::Form::POST);
		LabeledInput(TF, "Send to", "to", html::Input::EMAIL).SetValue(Smtp.sFrom);
		TF.Add<html::Button>("Send test email", html::Button::SUBMIT, html::Classes{"secondary"});
	}

	// security policy: how aggressively to recover from a reverted email-change takeover
	CB.Add<html::Heading>(3, "Security");
	{
		auto SF = CB.Add<html::Form>("/admin/settings/security");
		SF.SetMethod(html::Form::POST);
		{
			auto Label = SF.Add<html::Element>("label");
			Label.Add<html::Input>("force_pw_on_revert", "1", html::Input::CHECKBOX).SetChecked(bForcePwOnRevert);
			Label.AddText("Force a password reset when a reverted email change had already completed");
		}
		SF.Add<html::Paragraph>(html::Classes{"help"}).AddText(
		    "If an email change happens via a hijacked session and is later reverted from the old "
		    "address, the attacker may already have reset the password. On (recommended) makes the "
		    "revert force a fresh password; off is more convenient but less safe.");
		// the level of the pages of kssod itself. Every application has its own.
		SignInLevelSelect(SF, kFormat("Sign-in to the account and admin pages of {}", ServiceName()), "own_level", OwnLevel);
		SF.Add<html::Button>("Save security settings", html::Button::SUBMIT, html::Classes{"secondary"});
	}

	// the watchdog: alert mails to administrators, fed by the audit trail
	CB.Add<html::Heading>(3, "Alerts");
	{
		auto AF = CB.Add<html::Form>("/admin/settings/alerts");
		AF.SetMethod(html::Form::POST);
		{
			auto Label = AF.Add<html::Element>("label");
			Label.Add<html::Input>("enabled", "1", html::Input::CHECKBOX).SetChecked(Alerts.bEnabled);
			Label.AddText("Mail administrators about throttled sign-ins, guessed second factors, failed password re-checks and denied SSO access");
		}
		LabeledInput(AF, "Quiet period per signal and account (hours)", "cooldown_h", html::Input::NUMBER)
		    .SetValue(KString::to_string(Alerts.Cooldown.hours().count())).SetAttribute("min", "1").SetAttribute("max", "168");
		LabeledInput(AF, "At most this many alert mails per day", "daily_max", html::Input::NUMBER)
		    .SetValue(KString::to_string(Alerts.iDailyMax)).SetAttribute("min", "1").SetAttribute("max", "100");
		{
			auto Label = AF.Add<html::Element>("label");
			Label.Add<html::Input>("digest", "1", html::Input::CHECKBOX).SetChecked(Alerts.bDigest);
			Label.AddText("Daily digest of configuration changes (users, apps, roles, 2FA turned off, email changed)");
		}
		AF.Add<html::Paragraph>(html::Classes{"help"}).AddText(
		    "Mails go to every administrator with a verified email address and need the relay above. "
		    "Repeats within the quiet period are counted and reported with the next mail, never dropped. "
		    "The watchdog only reports - it never blocks anyone. Actions that rely on trust in an "
		    "administrator, such as a reset link shown to them or two-step verification they removed, "
		    "are always mailed to the other administrators, whatever is set here.");
		AF.Add<html::Button>("Save alert settings", html::Button::SUBMIT, html::Classes{"secondary"});
	}

	BackLink(CB, "/admin", "Back");
	SendPage(HTTP, Page, iStatus);
}

//-----------------------------------------------------------------------------
void RenderOneTimeLink(KRESTServer& HTTP, KStringView sAdmin, KStringView sTitle,
                       KStringView sText, KStringView sLink, KStringView sHelp)
//-----------------------------------------------------------------------------
{
	html::Page Page(sTitle, "en");
	auto Body = BeginPage(Page, sAdmin, /*bAdmin=*/true);
	auto Card = Body.Add<html::ui::Card>(sTitle);
	auto CB   = Card.Body();

	CB.Add<html::Paragraph>().AddText(sText);
	CB.Add<html::Preformatted>(html::Classes{"mono"}).AddText(sLink);
	CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(sHelp);

	BackLink(Body, "/admin/users", "Back to users");
	SendPage(HTTP, Page);
}

//-----------------------------------------------------------------------------
void RenderUsers(KRESTServer& HTTP, KStringView sUser, KSSOdUserStore& Users,
                 KStringView sMsg, bool bError, uint16_t iStatus,
                 const KJSON& Prefill)
//-----------------------------------------------------------------------------
{
	html::Page Page("Users", "en");
	auto Body = BeginPage(Page, sUser, /*bAdmin=*/true, /*bWide=*/true);

	// -- list --
	auto ListCard = Body.Add<html::ui::Card>("Users");
	auto LB       = ListCard.Body();

	// a confirmation shows above the list; an error stays with the add form below
	if (!bError) Msg(LB, sMsg, false);

	auto Table = LB.Add<html::ui::Table>(html::Classes{});
	Table.Headers({ "Username", "Name", "Email", "Admin", "Access", "" });

	for (const auto& User : Users.List())
	{
		auto Row = Table.AddRow();
		{
			auto NameCell = Row.Add<html::TableData>();
			NameCell.AddText(User.sUsername);
			if (User.bInvited)
			{
				NameCell.AddText(" ");
				auto Badge = NameCell.Add<html::Span>(html::Classes{"badge off"});
				Badge.SetAttribute("title", "No password yet - the user has not used the setup link");
				Badge.AddText("invited");
			}
		}
		Row.Add<html::TableData>(User.sName);
		Row.Add<html::TableData>(User.sEmail.empty() ? KStringView("—") : KStringView(User.sEmail));
		// admin status as a checkbox — scannable at a glance in a long list; toggling
		// it (with a confirm) promotes/demotes via /admin/users/admin. Your own status
		// is read-only (no self-lockout).
		{
			auto AdminCell = Row.Add<html::TableData>();
			if (User.sUsername == sUser)
			{
				AdminCell.Add<html::Input>("admin", "1", html::Input::CHECKBOX)
				         .SetChecked(true)
				         .SetAttribute("disabled", "disabled")
				         .SetAttribute("title", "You can't change your own admin status");
			}
			else
			{
				auto AF = AdminCell.Add<html::Form>("/admin/users/admin");
				AF.SetMethod(html::Form::POST);
				AF.Add<html::Input>("username", User.sUsername, html::Input::HIDDEN);
				AF.Add<html::Input>("admin", "1", html::Input::CHECKBOX)
				  .SetChecked(User.bAdmin)
				  .SetAttribute("onchange", "kssodConfirmAdmin(this)");
			}
		}
		// button-link to this user's full access grid (clients x roles)
		Row.Add<html::TableData>()
		   .Add<html::Link>(KStringView{}, "Manage").SetLink(QueryLink("/admin/users/access", "user", User.sUsername), false)
		   .SetClass(html::Classes{"btn"});
		auto Actions = Row.Add<html::TableData>();
		// edit name/email — allowed for any user (including yourself; no lockout risk)
		DataLink(Actions, QueryLink("/admin/users/edit", "username", User.sUsername), "Edit")
		       .SetClass(html::Classes{"btn"});
		if (User.bInvited)
		{
			// a new setup link: by mail when possible, else shown to you once
			auto Form = Actions.Add<html::Form>("/admin/users/invite");
			Form.SetMethod(html::Form::POST);
			Form.Add<html::Input>("username", User.sUsername, html::Input::HIDDEN);
			Form.Add<html::Button>("Invite again", html::Button::SUBMIT, html::Classes{"secondary"});
		}
		if (User.sUsername != sUser) // can't delete yourself (admin toggle lives in the Admin column)
		{
			auto Form = Actions.Add<html::Form>("/admin/users/delete");
			Form.SetMethod(html::Form::POST);
			Form.Add<html::Input>("username", User.sUsername, html::Input::HIDDEN);
			Form.Add<html::Button>("Delete");
		}
	}

	// -- add: collapsed disclosure, opened automatically on a validation error --
	auto Det = LB.Add<html::Element>("details", html::Classes{"add"});
	if (bError) Det.SetAttribute("open", true);
	Det.Add<html::Element>("summary").AddText("+ Add new user");
	if (bError) Msg(Det, sMsg, true);
	auto Form = Det.Add<html::Form>("/admin/users/add");
	Form.SetMethod(html::Form::POST);
	Form.Add<html::Paragraph>(html::Classes{"help"}).AddText(
	    "The new user chooses their own password with a setup link. With email configured and an "
	    "address given, kssod mails the link to that address. Otherwise it shows you the link once, "
	    "to pass on.");
	LabeledInput(Form, "Username", "username", html::Input::TEXT).SetValue(PrefillVal(Prefill, "username"));
	LabeledInput(Form, "Full name", "name",    html::Input::TEXT, /*bRequired=*/false).SetValue(PrefillVal(Prefill, "name"));
	LabeledInput(Form, "Email",     "email",   html::Input::EMAIL, /*bRequired=*/false).SetValue(PrefillVal(Prefill, "email"));
	{
		auto Label = Form.Add<html::Element>("label");
		Label.Add<html::Input>("is_admin", "1", html::Input::CHECKBOX).SetChecked(PrefillChecked(Prefill, "is_admin"));
		Label.AddText("Administrator");
	}
	Form.Add<html::Button>("Add user");

	BackLink(Body);
	SendPage(HTTP, Page, iStatus);
}

//-----------------------------------------------------------------------------
/// edit a user's profile (name + email). The username is the account key and is
/// not editable. Changing the email runs through the reset-and-notify path.
void RenderUserEdit(KRESTServer& HTTP, KStringView sAdmin, KStringView sTargetUser,
                    KStringView sName, KStringView sEmail, const SignInHelp& Help,
                    const KSSOdUserStore::ScheduledEmail& Scheduled,
                    KStringView sMsg, bool bError, uint16_t iStatus)
//-----------------------------------------------------------------------------
{
	html::Page Page("Edit user", "en");
	auto Body = BeginPage(Page, sAdmin, /*bAdmin=*/true);
	auto Card = Body.Add<html::ui::Card>(kFormat("Edit user — {}", sTargetUser));
	auto CB   = Card.Body();
	CB.Add<html::Paragraph>(html::Classes{"muted"}).AddText("The username is the account key and cannot be changed.");
	Msg(CB, sMsg, bError);

	auto Form = CB.Add<html::Form>("/admin/users/edit");
	Form.SetMethod(html::Form::POST);
	Form.Add<html::Input>("username", sTargetUser, html::Input::HIDDEN);
	LabeledInput(Form, "Full name", "name",  html::Input::TEXT,  /*bRequired=*/false).SetValue(sName);
	LabeledInput(Form, "Email",     "email", html::Input::EMAIL, /*bRequired=*/false).SetValue(sEmail);
	Form.Add<html::Paragraph>(html::Classes{"help"}).AddText(
	    Help.bInvited ? "Changing the email makes the open setup link invalid. With email configured, a new "
	                    "one goes to the new address."
	  : Help.bByMail  ? "The address is confirmed, and password recovery goes to it. A change takes effect only "
	                    "after 72 hours, and the old address can cancel it until then. The other administrators "
	                    "are told about it."
	  :                 "A changed address takes effect at once. It stays unconfirmed until the user confirms "
	                    "it, and email-based two-step verification turns off.");

	// Cancel left of Save, matching the app-edit page
	auto Actions = Form.Add<html::Div>(html::Classes{"actions"});
	Actions.Add<html::Link>("/admin/users", "Cancel").SetClass(html::Classes{"btn"});
	Actions.Add<html::Button>("Save changes");

	if (Scheduled.bSet)
	{
		auto Warn = CB.Add<html::Div>(html::Classes{"warnbox"});
		Warn.Add<html::Paragraph>().AddText(Scheduled.sEmail.empty()
		    ? kFormat("{} scheduled the removal of the address. It takes effect on {}, unless the old "
		              "address cancels it before.", Scheduled.sBy, FormatUTC(Scheduled.tWhen))
		    : kFormat("{} scheduled a change of the address to {}. It takes effect on {}, unless the old "
		              "address cancels it before.", Scheduled.sBy, Scheduled.sEmail, FormatUTC(Scheduled.tWhen)));
		auto WF = Warn.Add<html::Form>("/admin/users/email/withdraw");
		WF.SetMethod(html::Form::POST);
		WF.Add<html::Input>("username", sTargetUser, html::Input::HIDDEN);
		WF.Add<html::Button>("Withdraw the change", html::Button::SUBMIT, html::Classes{"secondary"});
	}

	// help for a user who cannot sign in. With a relay and a verified address the
	// links go to the user's mailbox only; without, the administrator is trusted
	// and every such action is reported to the other administrators.
	CB.Add<html::Heading>(3, "Sign-in help");

	if (Help.bInvited)
	{
		CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(
		    "The account is not set up yet. Use \"Invite again\" in the user list for a new setup link.");
	}
	else
	{
		CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(Help.bByMail
		    ? kFormat("Links go by mail to {}, you do not see them.", sEmail)
		    : KString("kssod cannot mail this user, so you see each link once and pass it on. Every such "
		              "action is reported to the other administrators."));

		auto Reset = CB.Add<html::Form>("/admin/users/reset");
		Reset.SetMethod(html::Form::POST);
		Reset.Add<html::Input>("username", sTargetUser, html::Input::HIDDEN);
		Reset.Add<html::Button>(Help.bByMail ? "Send a password reset link" : "Create a password reset link",
		                        html::Button::SUBMIT, html::Classes{"secondary"});

		if (Help.bTotp || (Help.bEmailOtp && !Help.bByMail))
		{
			auto TwoFA = CB.Add<html::Form>("/admin/users/2fa");
			TwoFA.SetMethod(html::Form::POST);
			TwoFA.Add<html::Input>("username", sTargetUser, html::Input::HIDDEN);
			TwoFA.Add<html::Button>(Help.bByMail ? "Send a link to remove the authenticator app"
			                                     : "Remove two-step verification",
			                        html::Button::SUBMIT, html::Classes{"secondary"});
			CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(Help.bByMail
			    ? "The user confirms the removal with the password. Within 7 days after a password "
			      "reset by link it is refused, so that the mailbox alone cannot remove both factors."
			    : "A reset link sets only the password, two-step verification stays on. Remove it "
			      "only when the user lost the device and the backup codes.");
		}

		if (Help.bPasskeys)
		{
			auto Passkey = CB.Add<html::Form>("/admin/users/passkey/new");
			Passkey.SetMethod(html::Form::POST);
			Passkey.Add<html::Input>("username", sTargetUser, html::Input::HIDDEN);
			Passkey.Add<html::Button>(Help.bByMail ? "Send a link for a new passkey"
			                                       : "Create a link for a new passkey",
			                          html::Button::SUBMIT, html::Classes{"secondary"});
			CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(Help.bByMail
			    ? "For a user who lost the passkey. The user confirms the link with the password. "
			      "Within 7 days after a password reset by link it is refused, so that the mailbox "
			      "alone cannot open the account."
			    : "For a user who lost the passkey. You pass the link on, and the user confirms it "
			      "with the password.");
		}

		if (Help.bPasskey)
		{
			auto Passkey = CB.Add<html::Form>("/admin/users/passkey");
			Passkey.SetMethod(html::Form::POST);
			Passkey.Add<html::Input>("username", sTargetUser, html::Input::HIDDEN);
			Passkey.Add<html::Button>(Help.bByMail ? "Send a link to sign in without a passkey"
			                                       : "Turn off the requirement of a passkey",
			                          html::Button::SUBMIT, html::Classes{"secondary"});
			CB.Add<html::Paragraph>(html::Classes{"help"}).AddText(Help.bByMail
			    ? "The account requires a passkey to sign in. The user confirms the link with the "
			      "password. Within 7 days after a password reset by link it is refused, so that the "
			      "mailbox alone cannot open the account."
			    : "The account requires a passkey to sign in, and a reset link sets only the password. "
			      "Turn the requirement off only when the user lost every passkey.");
		}
	}

	SendPage(HTTP, Page, iStatus);
}

//-----------------------------------------------------------------------------
/// blunt confirmation before deleting a user (and their assignments)
void RenderUserDeleteConfirm(KRESTServer& HTTP, KStringView sAdmin, KStringView sTargetUser, KSSOdUserStore& Users)
//-----------------------------------------------------------------------------
{
	std::size_t nAssign = 0;
	for (const auto& A : Users.ListAllAssignments()) { if (A.sUsername == sTargetUser) ++nAssign; }

	html::Page Page("Delete user", "en");
	auto Body = BeginPage(Page, sAdmin, /*bAdmin=*/true);
	auto Card = Body.Add<html::ui::Card>(kFormat("Delete user — {}", sTargetUser));
	auto CB   = Card.Body();

	auto Warn = CB.Add<html::Div>(html::Classes{"warnbox"});
	Warn.Add<html::Paragraph>()
	    .AddRawText("<strong>This permanently deletes the user and cannot be undone.</strong>");
	Warn.Add<html::Paragraph>().AddText(kFormat(
		"Deleting \"{}\" also removes their {} app assignment(s) and the roles granted there. "
		"They lose access to every app immediately, and the data is gone for good.",
		sTargetUser, nAssign));
	if (Users.IsInvited(sTargetUser))
	{
		Warn.Add<html::Paragraph>().AddText(kFormat(
			"The account was never set up, so no app knows it, and the name \"{}\" can be used again.",
			sTargetUser));
	}
	else
	{
		Warn.Add<html::Paragraph>().AddText(kFormat(
			"The name \"{}\" stays reserved afterwards. Apps know the account by its name, so a new "
			"account under it would be the same user for them.",
			sTargetUser));
	}

	auto Actions = CB.Add<html::Div>(html::Classes{"actions"});
	Actions.Add<html::Link>("/admin/users", "Cancel").SetClass(html::Classes{"btn"});
	auto Form = Actions.Add<html::Form>("/admin/users/delete");
	Form.SetMethod(html::Form::POST);
	Form.Add<html::Input>("username",  sTargetUser, html::Input::HIDDEN);
	Form.Add<html::Input>("confirmed", "1",         html::Input::HIDDEN);
	Form.Add<html::Button>("Delete permanently").SetClass(html::Classes{"danger"});

	BackLink(Body, "/admin/users", "Back to users");
	SendPage(HTTP, Page);
}

//-----------------------------------------------------------------------------
void RenderClients(KRESTServer& HTTP, KStringView sUser, KSSOdClientStore& Clients,
                   KStringView sMsg, bool bError, uint16_t iStatus,
                   const KJSON& Prefill)
//-----------------------------------------------------------------------------
{
	html::Page Page("Apps", "en");
	auto Body = BeginPage(Page, sUser, /*bAdmin=*/true, /*bWide=*/true);

	// -- list --
	auto ListCard = Body.Add<html::ui::Card>("Apps");
	auto LB       = ListCard.Body();
	// bridge the terminology: "app" is the term we use; OIDC calls the same thing
	// a "relying party" (the app relying on this provider) or a "client"
	LB.Add<html::Paragraph>(html::Classes{"subtitle"})
	  .AddText("Applications that sign their users in through this provider. In OIDC an app is called a \"relying party\" "
	           "(it relies on us to authenticate) and is identified by a \"client ID\".");
	LB.Add<html::Paragraph>(html::Classes{"muted"})
	  .AddText("Use \"Manage\" (under Users & roles) to control who may sign in to an app and what roles they receive in "
	           "its tokens, and \"Edit\" to change an app's settings.");

	auto Table = LB.Add<html::ui::Table>(html::Classes{});
	Table.Headers({ "Client ID", "Type", "Redirect URIs", "Scopes", "Access", "Sign-in", "Users & roles", "" });

	for (const auto& Info : Clients.List())
	{
		const auto& Client = Info.Client;
		auto Row = Table.AddRow();
		Row.Add<html::TableData>(Client.sClientID);
		Row.Add<html::TableData>(Client.bPublic ? "public" : "confidential");
		KString sRedirects; sRedirects.Join(Client.RedirectURIs, " ");
		KString sScopes;    sScopes   .Join(Client.Scopes,       " ");
		Row.Add<html::TableData>(sRedirects, html::Classes{"mono"});
		Row.Add<html::TableData>(sScopes);
		// who may sign in: every signed-in kssod user, or only assigned ones
		auto AccessCell = Row.Add<html::TableData>(Info.bRequireAssignment ? "Assigned only" : "All users");
		AccessCell.SetAttribute("title", Info.bRequireAssignment ? "Only assigned users can sign in"
		                                                         : "Any signed-in user can sign in");
		// what the sign-in has to show
		Row.Add<html::TableData>(KSSOdSignIn::GetLabel(Info.SignInLevel));
		// button-link to the per-client user assignment + role management page
		Row.Add<html::TableData>()
		   .Add<html::Link>(KStringView{}, "Manage").SetLink(QueryLink("/admin/clients/access", "client_id", Client.sClientID), false)
		   .SetClass(html::Classes{"btn"});
		// actions: edit the app's settings, or delete it
		auto Actions = Row.Add<html::TableData>();
		DataLink(Actions, QueryLink("/admin/clients/edit", "client_id", Client.sClientID), "Edit")
		       .SetClass(html::Classes{"btn"});
		auto Form = Actions.Add<html::Form>("/admin/clients/delete");
		Form.SetMethod(html::Form::POST);
		Form.Add<html::Input>("client_id", Client.sClientID, html::Input::HIDDEN);
		Form.Add<html::Button>("Delete");
	}

	// -- add: collapsed disclosure, opened automatically when a validation error
	//    must be shown (so the message + the re-filled values are visible) --
	auto Det = LB.Add<html::Element>("details", html::Classes{"add"});
	if (bError) Det.SetAttribute("open", true);
	Det.Add<html::Element>("summary").AddText("+ Add new app");
	Msg(Det, sMsg, bError);
	auto Form = Det.Add<html::Form>("/admin/clients/add");
	Form.SetMethod(html::Form::POST);
	LabeledInput(Form, "Client ID", "client_id", html::Input::TEXT).SetValue(PrefillVal(Prefill, "client_id"));

	// the real question behind confidential/public: does a backend YOU run finish
	// the login (and hold the secret), or does code on the user's device do it?
	// Checked = confidential (default for a fresh form); the secret field below
	// is shown only while this is checked.
	{
		auto Label = Form.Add<html::Element>("label");
		// default to confidential on a fresh form; on a re-render follow what was submitted
		bool bConfidential = kjson::Exists(Prefill, "confidential") ? PrefillChecked(Prefill, "confidential") : true;
		Label.Add<html::Input>("confidential", "1", html::Input::CHECKBOX).SetChecked(bConfidential);
		Label.AddText("Has its own backend — the login is completed on a server you run, not in the browser or mobile app");
	}
	Form.Add<html::Paragraph>(html::Classes{"help"})
	    .AddText("Decisive question: who exchanges the login code for tokens at the end? A server you run -> keep this "
	             "checked; it holds the secret below. The browser or mobile app itself -> uncheck it; it has nowhere to "
	             "keep a secret and uses PKCE instead.");

	// the secret field is shown via CSS only while the box above is checked
	{
		auto SecretField = Form.Add<html::Div>(html::Classes{"secretfield"});
		LabeledInput(SecretField, "Client secret", "secret", html::Input::TEXT, /*bRequired=*/false)
		    .SetValue(PrefillVal(Prefill, "secret")).SetAttribute("id", "client_secret_field");
		SecretField.Add<html::Button>("Generate", html::Button::BUTTON, html::Classes{"secondary"})
		           .SetAttribute("onclick", "kssodGenSecret()");
		SecretField.Add<html::Paragraph>(html::Classes{"help"})
		           .AddText("A password only this provider and the app's backend know. The backend presents it when "
		                    "it exchanges the login code for tokens — and because it stays on your server, no user can read it.");
	}

	LabeledTextArea(Form, "Redirect URIs (one per line)", "redirect_uris", "https://app.example.com/auth/callback", PrefillVal(Prefill, "redirect_uris"));
	LabeledTextArea(Form, "Post-logout redirect URIs (one per line)", "postlogout_uris", {}, PrefillVal(Prefill, "postlogout_uris"));
	LabeledInput(Form, "Scopes (space separated)", "scopes", html::Input::TEXT, /*bRequired=*/false).SetValue(PrefillVal(Prefill, "scopes", "openid profile email"));
	// the client declares the role catalog it supports (Azure appRoles style);
	// admins then assign from these, and can still edit the catalog afterwards
	LabeledInput(Form, "Supported roles (space separated, optional)", "supported_roles", html::Input::TEXT, /*bRequired=*/false).SetValue(PrefillVal(Prefill, "supported_roles"));
	{
		auto Label = Form.Add<html::Element>("label");
		Label.Add<html::Input>("require_assignment", "1", html::Input::CHECKBOX).SetChecked(PrefillChecked(Prefill, "require_assignment"));
		Label.AddText("Restrict to assigned users only");
	}
	// re-authentication policy: how this app interacts with single sign-on
	{
		auto Label = Form.Add<html::Element>("label");
		Label.Add<html::Input>("force_login", "1", html::Input::CHECKBOX).SetChecked(PrefillChecked(Prefill, "force_login"));
		Label.AddText("Always ask for the password (skip single sign-on for this app)");
	}
	SignInLevelSelect(Form, "Sign-in", "auth_level", KSSOdSignIn::FromName(PrefillVal(Prefill, "auth_level")));
	LabeledInput(Form, "Re-authenticate if login older than — e.g. 30m, 1h, 2h30m (0 = no limit)", "max_auth_age", html::Input::TEXT, /*bRequired=*/false).SetValue(PrefillVal(Prefill, "max_auth_age"));
	Form.Add<html::Paragraph>(html::Classes{"help"})
	    .AddText("Forces a fresh login when the single sign-on session is older than this, even if the user is still signed in. "
	             "Useful for sensitive apps. Leave 0 and unchecked for normal single sign-on.");
	LabeledInput(Form, "Access token lifetime — e.g. 5m, 1h (empty = server default)", "access_ttl", html::Input::TEXT, /*bRequired=*/false).SetValue(PrefillVal(Prefill, "access_ttl"));
	Form.Add<html::Paragraph>(html::Classes{"help"})
	    .AddText("How long the app may use an access token before it has to renew it, at most 24h. "
	             "A removed role or a blocked user takes effect at the app after this time at the latest.");
	Form.Add<html::Button>("Add app");

	BackLink(Body);
	SendPage(HTTP, Page, iStatus);
}

//-----------------------------------------------------------------------------
/// edit an existing app's settings. Mirrors the "add" form, but the client ID is
/// fixed and the secret is optional (blank keeps the current one). The role
/// catalog is managed on the per-app "Manage" page, so it is not shown here.
/// Values carries the field contents (from the stored client on GET, or from the
/// submitted form on a validation error).
void RenderClientEdit(KRESTServer& HTTP, KStringView sUser, KStringView sClientID,
                      const KJSON& Values, KStringView sMsg, bool bError, uint16_t iStatus)
//-----------------------------------------------------------------------------
{
	html::Page Page("Edit app", "en");
	auto Body = BeginPage(Page, sUser, /*bAdmin=*/true);
	auto Card = Body.Add<html::ui::Card>(kFormat("Edit app — {}", sClientID));
	auto CB   = Card.Body();
	CB.Add<html::Paragraph>(html::Classes{"muted"}).AddText("The client ID is the app's key and cannot be changed.");
	Msg(CB, sMsg, bError);

	auto Form = CB.Add<html::Form>("/admin/clients/edit");
	Form.SetMethod(html::Form::POST);
	Form.Add<html::Input>("client_id", sClientID, html::Input::HIDDEN);

	// confidential/public (checked = confidential); secret field shown only while checked
	{
		auto Label = Form.Add<html::Element>("label");
		Label.Add<html::Input>("confidential", "1", html::Input::CHECKBOX).SetChecked(PrefillChecked(Values, "confidential"));
		Label.AddText("Has its own backend — the login is completed on a server you run, not in the browser or mobile app");
	}
	{
		auto SecretField = Form.Add<html::Div>(html::Classes{"secretfield"});
		LabeledInput(SecretField, "New client secret (leave blank to keep the current one)", "secret", html::Input::TEXT, /*bRequired=*/false)
		    .SetAttribute("id", "client_secret_field");
		SecretField.Add<html::Button>("Generate", html::Button::BUTTON, html::Classes{"secondary"})
		           .SetAttribute("onclick", "kssodGenSecret()");
		SecretField.Add<html::Paragraph>(html::Classes{"help"})
		           .AddText("Only fill this in to rotate the secret. Switching the app to \"no own backend\" clears the secret.");
	}

	LabeledTextArea(Form, "Redirect URIs (one per line)", "redirect_uris", "https://app.example.com/auth/callback", PrefillVal(Values, "redirect_uris"));
	LabeledTextArea(Form, "Post-logout redirect URIs (one per line)", "postlogout_uris", {}, PrefillVal(Values, "postlogout_uris"));
	LabeledInput(Form, "Scopes (space separated)", "scopes", html::Input::TEXT, /*bRequired=*/false).SetValue(PrefillVal(Values, "scopes"));
	{
		auto Label = Form.Add<html::Element>("label");
		Label.Add<html::Input>("require_assignment", "1", html::Input::CHECKBOX).SetChecked(PrefillChecked(Values, "require_assignment"));
		Label.AddText("Restrict to assigned users only");
	}
	// re-authentication policy: how this app interacts with single sign-on
	{
		auto Label = Form.Add<html::Element>("label");
		Label.Add<html::Input>("force_login", "1", html::Input::CHECKBOX).SetChecked(PrefillChecked(Values, "force_login"));
		Label.AddText("Always ask for the password (skip single sign-on for this app)");
	}
	SignInLevelSelect(Form, "Sign-in", "auth_level", KSSOdSignIn::FromName(PrefillVal(Values, "auth_level")));
	LabeledInput(Form, "Re-authenticate if login older than — e.g. 30m, 1h, 2h30m (0 = no limit)", "max_auth_age", html::Input::TEXT, /*bRequired=*/false).SetValue(PrefillVal(Values, "max_auth_age"));
	Form.Add<html::Paragraph>(html::Classes{"help"})
	    .AddText("Forces a fresh login when the single sign-on session is older than this, even if the user is still signed in. "
	             "Leave 0 and unchecked for normal single sign-on.");
	LabeledInput(Form, "Access token lifetime — e.g. 5m, 1h (empty = server default)", "access_ttl", html::Input::TEXT, /*bRequired=*/false).SetValue(PrefillVal(Values, "access_ttl"));
	Form.Add<html::Paragraph>(html::Classes{"help"})
	    .AddText("How long the app may use an access token before it has to renew it, at most 24h. "
	             "A removed role or a blocked user takes effect at the app after this time at the latest.");
	Form.Add<html::Paragraph>(html::Classes{"help"})
	    .AddText("Manage this app's role catalog and user assignments on its \"Manage\" page.");

	// Cancel (back to the list, no changes) left of the primary Save action, per
	// the Apple/web convention - and consistent with the delete-confirm pages. The
	// Cancel link replaces the separate back link. Save stays the only submit, so
	// it remains the Enter-key default regardless of DOM order.
	auto Actions = Form.Add<html::Div>(html::Classes{"actions"});
	Actions.Add<html::Link>("/admin/clients", "Cancel").SetClass(html::Classes{"btn"});
	Actions.Add<html::Button>("Save changes");

	SendPage(HTTP, Page, iStatus);
}

//-----------------------------------------------------------------------------
/// blunt confirmation before deleting an app (and everything tied to it)
void RenderClientDeleteConfirm(KRESTServer& HTTP, KStringView sAdmin, KStringView sClientID, KSSOdUserStore& Users)
//-----------------------------------------------------------------------------
{
	std::size_t nRoles  = Users.ListRoles(sClientID).size();
	std::size_t nAssign = Users.ListAssignments(sClientID).size();

	html::Page Page("Delete app", "en");
	auto Body = BeginPage(Page, sAdmin, /*bAdmin=*/true);
	auto Card = Body.Add<html::ui::Card>(kFormat("Delete app — {}", sClientID));
	auto CB   = Card.Body();

	auto Warn = CB.Add<html::Div>(html::Classes{"warnbox"});
	Warn.Add<html::Paragraph>()
	    .AddRawText("<strong>This permanently deletes the app and cannot be undone.</strong>");
	Warn.Add<html::Paragraph>().AddText(kFormat(
		"Deleting \"{}\" also removes its {} defined role(s) and {} user assignment(s) to this app. "
		"Every user who signs in through it loses access immediately, and the role/assignment data is gone for good.",
		sClientID, nRoles, nAssign));

	auto Actions = CB.Add<html::Div>(html::Classes{"actions"});
	Actions.Add<html::Link>("/admin/clients", "Cancel").SetClass(html::Classes{"btn"});
	auto Form = Actions.Add<html::Form>("/admin/clients/delete");
	Form.SetMethod(html::Form::POST);
	Form.Add<html::Input>("client_id", sClientID, html::Input::HIDDEN);
	Form.Add<html::Input>("confirmed", "1",       html::Input::HIDDEN);
	Form.Add<html::Button>("Delete permanently").SetClass(html::Classes{"danger"});

	BackLink(Body, "/admin/clients", "Back to apps");
	SendPage(HTTP, Page);
}

//-----------------------------------------------------------------------------
void RenderClientAccess(KRESTServer& HTTP, KStringView sUser, KStringView sClientID,
                        KSSOdUserStore& Users, KStringView sMsg, bool bError, uint16_t iStatus,
                        const KJSON& Prefill)
//-----------------------------------------------------------------------------
{
	html::Page Page("Client access", "en");
	auto Body = BeginPage(Page, sUser, /*bAdmin=*/true, /*bWide=*/true);

	std::vector<KString> Roles    = Users.ListRoles(sClientID);
	KString              sDefault = Users.DefaultRole(sClientID);

	// ---- role catalog: define the roles available for this client ----
	auto RoleCard = Body.Add<html::ui::Card>(kFormat("Roles — {}", sClientID));
	auto RB       = RoleCard.Body();
	Msg(RB, sMsg, bError); // validation messages from add/assign land here
	if (Roles.empty())
	{
		RB.Add<html::Paragraph>(html::Classes{"muted"}).AddText("No roles defined yet.");
	}
	else
	{
		auto RoleTable = RB.Add<html::ui::Table>(html::Classes{});
		RoleTable.Headers({ "Role", "Default", "" });
		for (const auto& sRole : Roles)
		{
			bool bIsDefault = (sRole == sDefault);
			auto Row = RoleTable.AddRow();
			Row.Add<html::TableData>(sRole);
			// default column: mark the default, or offer to make this one default
			auto DefCell = Row.Add<html::TableData>();
			auto DefForm = DefCell.Add<html::Form>("/admin/clients/roles/default");
			DefForm.SetMethod(html::Form::POST);
			DefForm.Add<html::Input>("client_id", sClientID, html::Input::HIDDEN);
			// clicking toggles: a default role's button clears it, others set it
			DefForm.Add<html::Input>("role", bIsDefault ? KStringView{} : KStringView(sRole), html::Input::HIDDEN);
			DefForm.Add<html::Button>(bIsDefault ? "default (click to clear)" : "make default",
			                          html::Button::SUBMIT, html::Classes{"secondary"});
			auto Actions = Row.Add<html::TableData>();
			auto Form    = Actions.Add<html::Form>("/admin/clients/roles/delete");
			Form.SetMethod(html::Form::POST);
			Form.Add<html::Input>("client_id", sClientID, html::Input::HIDDEN);
			Form.Add<html::Input>("role",      sRole,     html::Input::HIDDEN);
			Form.Add<html::Button>("Delete");
		}
		RB.Add<html::Paragraph>(html::Classes{"muted"})
		  .AddText("The default role is granted automatically when a user gets access without an explicit role. "
		           "Deleting a role also removes it from every user it was granted to.");
	}
	{
		auto Form = RB.Add<html::Form>("/admin/clients/roles/add");
		Form.SetMethod(html::Form::POST);
		Form.Add<html::Input>("client_id", sClientID, html::Input::HIDDEN);
		LabeledInput(Form, "New role name", "role", html::Input::TEXT).SetValue(PrefillVal(Prefill, "role"));
		Form.Add<html::Button>("Add role");
	}

	// ---- current members ----
	auto MemberCard = Body.Add<html::ui::Card>("Members");
	auto MB         = MemberCard.Body();
	auto Members    = Users.ListAssignments(sClientID);
	if (Members.empty())
	{
		MB.Add<html::Paragraph>(html::Classes{"muted"}).AddText("No users assigned yet.");
	}
	else
	{
		// read-only overview; access + roles are managed per user in the grid
		auto Table = MB.Add<html::ui::Table>(html::Classes{});
		Table.Headers({ "User", "Status", "Roles" });
		for (const auto& A : Members)
		{
			auto Row = Table.AddRow();
			// the user name links to that user's full access grid (edit there)
			DataLink(Row.Add<html::TableData>(), QueryLink("/admin/users/access", "user", A.sUsername), A.sUsername);
			auto Status = Row.Add<html::TableData>();
			if (A.bAccess) Status.AddText("active");
			else           Status.Add<html::Span>(html::Classes{"muted"}).AddText("suspended");
			Row.Add<html::TableData>(A.sRoles.empty() ? KStringView("—") : KStringView(A.sRoles));
		}
	}

	// access + roles are granted/suspended per user in the grid (suspending keeps
	// the roles; there is no separate "remove from app" - it would be identical to
	// suspend in the SSO flow, only losing the remembered roles)
	MB.Add<html::Paragraph>(html::Classes{"muted"})
	  .AddText("To grant or suspend access, open a user's access grid (click their name above, "
	           "or use \"Manage access\" on the Users page) and tick this app's roles.");

	BackLink(Body, "/admin/clients", "Back to apps");
	SendPage(HTTP, Page, iStatus);
}

//-----------------------------------------------------------------------------
/// global "by user" overview: a users x clients matrix, each cell showing the
/// roles that user holds at that client. The user name links to the per-user
/// editor below.
void RenderAccessOverview(KRESTServer& HTTP, KStringView sAdmin,
                          KSSOdUserStore& Users, KSSOdClientStore& Clients)
//-----------------------------------------------------------------------------
{
	html::Page Page("Access overview", "en");
	auto Body = BeginPage(Page, sAdmin, /*bAdmin=*/true, /*bWide=*/true);
	auto Card = Body.Add<html::ui::Card>("Users & access");
	auto CB   = Card.Body();
	CB.Add<html::Paragraph>(html::Classes{"muted"})
	  .AddText("Roles each user holds at each client. Click a user to edit all of their access on one screen.");

	auto ClientList = Clients.List();

	// user -> client -> assignment (roles + access flag)
	std::map<KString, std::map<KString, KSSOdUserStore::GlobalAssignment>> Grid;
	for (const auto& A : Users.ListAllAssignments()) Grid[A.sUsername][A.sClientID] = A;

	std::vector<KStringView> Headers { "User" };
	for (const auto& Info : ClientList) Headers.push_back(Info.Client.sClientID);

	auto Table = CB.Add<html::ui::Table>(html::Classes{});
	Table.Headers(Headers);

	for (const auto& U : Users.List())
	{
		auto Row = Table.AddRow();
		DataLink(Row.Add<html::TableData>(), QueryLink("/admin/users/access", "user", U.sUsername), U.sUsername);

		auto uit = Grid.find(U.sUsername);
		for (const auto& Info : ClientList)
		{
			auto Cell = Row.Add<html::TableData>();
			const KSSOdUserStore::GlobalAssignment* pA = nullptr;
			if (uit != Grid.end())
			{
				auto cit = uit->second.find(Info.Client.sClientID);
				if (cit != uit->second.end()) pA = &cit->second;
			}
			if      (!pA)             Cell.Add<html::Span>(html::Classes{"muted"}).AddText("—");
			else if (!pA->bAccess)    Cell.Add<html::Span>(html::Classes{"muted"}).AddText("suspended");
			else if (pA->sRoles.empty()) Cell.Add<html::Span>(html::Classes{"muted"}).AddText("(access)");
			else                      Cell.AddText(pA->sRoles);
		}
	}

	BackLink(Body);
	SendPage(HTTP, Page);
}

//-----------------------------------------------------------------------------
/// per-user grid: one row per client, with an Access checkbox and that client's
/// role checkboxes (pre-ticked to the user's current grants). One submit writes
/// the user's complete access across every client.
void RenderUserAccess(KRESTServer& HTTP, KStringView sAdmin, KStringView sTargetUser,
                      KSSOdUserStore& Users, KSSOdClientStore& Clients,
                      KStringView sMsg, bool bError, uint16_t iStatus)
//-----------------------------------------------------------------------------
{
	html::Page Page("User access", "en");
	auto Body = BeginPage(Page, sAdmin, /*bAdmin=*/true, /*bWide=*/true);
	auto Card = Body.Add<html::ui::Card>(kFormat("Access — {}", sTargetUser));
	auto CB   = Card.Body();
	Msg(CB, sMsg, bError);

	// this user's current roles + access flag per client
	std::map<KString, std::vector<KString>> CurrentRoles;
	std::map<KString, bool>                 CurrentAccess;
	for (const auto& A : Users.ListAllAssignments())
	{
		if (A.sUsername == sTargetUser)
		{
			KSimpleSpacedWords Roles(A.sRoles);
			CurrentRoles[A.sClientID].assign(Roles->begin(), Roles->end());
			CurrentAccess[A.sClientID] = A.bAccess;
		}
	}

	auto Form = CB.Add<html::Form>(QueryLink("/admin/users/access/save", "user", sTargetUser));
	Form.SetMethod(html::Form::POST);

	auto Table = Form.Add<html::ui::Table>(html::Classes{});
	Table.Headers({ "Client", "Access", "Roles" });

	auto ClientList = Clients.List();
	for (std::size_t i = 0; i < ClientList.size(); ++i)
	{
		const auto&    Info      = ClientList[i];
		const KString& sClientID = Info.Client.sClientID;

		auto rit = CurrentRoles.find(sClientID);
		const std::vector<KString>* pRoles = (rit != CurrentRoles.end()) ? &rit->second : nullptr;
		auto ait = CurrentAccess.find(sClientID);
		bool bActive = (ait != CurrentAccess.end()) && ait->second; // access on iff active row

		auto Row = Table.AddRow();

		auto NameCell = Row.Add<html::TableData>();
		NameCell.AddText(sClientID);
		NameCell.Add<html::Break>();
		// this describes the APP's access model (not the user's status): an app
		// open to all signed-in users, or restricted to assigned ones
		auto Policy = NameCell.Add<html::Span>(html::Classes{"muted"});
		Policy.SetAttribute("title", Info.bRequireAssignment ? "Only assigned users can sign in to this app"
		                                                     : "Any signed-in user can use this app");
		Policy.AddText(Info.bRequireAssignment ? "Assigned only" : "All users");

		// Access checkbox reflects the access flag; the role checkboxes below are
		// pre-ticked from the stored roles regardless, so a suspended user's roles
		// stay visible and are restored when access is re-enabled.
		auto AccessCell = Row.Add<html::TableData>();
		AccessCell.Add<html::Input>(kFormat("access_{}", i), "1", html::Input::CHECKBOX).SetChecked(bActive);

		auto RoleCell = Row.Add<html::TableData>();
		auto    Defined  = Users.ListRoles(sClientID);
		KString sDefault = Users.DefaultRole(sClientID);
		if (Defined.empty())
		{
			RoleCell.Add<html::Span>(html::Classes{"muted"}).AddText("— no roles —");
		}
		else
		{
			for (std::size_t j = 0; j < Defined.size(); ++j)
			{
				const KString& sRole = Defined[j];
				bool bChecked = false;
				if (pRoles) { for (const auto& r : *pRoles) { if (r == sRole) { bChecked = true; break; } } }

				KString sLabel = sRole;
				if (sRole == sDefault) sLabel += " (default)";
				auto Label = RoleCell.Add<html::Element>("label", html::Classes{"role"});
				Label.Add<html::Input>(kFormat("role_{}_{}", i, j), "1", html::Input::CHECKBOX).SetChecked(bChecked);
				Label.AddText(sLabel);
			}
		}
	}

	// action row: Cancel (discards, back to overview) on the left, the primary
	// Save all on the right - the web/macOS/Material convention
	auto Actions = Form.Add<html::Div>(html::Classes{"actions"});
	Actions.Add<html::Link>("/admin/access", "Cancel").SetClass(html::Classes{"btn"});
	Actions.Add<html::Button>("Save all");

	SendPage(HTTP, Page, iStatus);
}

//-----------------------------------------------------------------------------
/// the 403 page shown when a signed-in non-admin hits an admin-only route
/// (GateAdmin, which lives in kssod.cpp, calls this on the not-admin branch)
void RenderForbidden(KRESTServer& HTTP, KStringView sUser)
//-----------------------------------------------------------------------------
{
	html::Page Page("Forbidden", "en");
	auto Body = BeginPage(Page, sUser, /*bAdmin=*/false);
	auto Card = Body.Add<html::ui::Card>("Forbidden");
	Card.Body().Add<html::Paragraph>().AddText("You need administrator rights to view this page.");
	SendPage(HTTP, Page, 403);

} // RenderForbidden
