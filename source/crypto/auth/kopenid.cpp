/*
 //
 // DEKAF(tm): Lighter, Faster, Smarter(tm)
 //
 // Copyright (c) 2019, Ridgeware, Inc.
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
 //
 */

#include <dekaf2/crypto/auth/kopenid.h>
#include <dekaf2/rest/framework/krestclient.h>
#include <dekaf2/core/logging/klog.h>
#include <dekaf2/crypto/encoding/kbase64.h>
#include <dekaf2/crypto/rsa/krsasign.h>
#include <dekaf2/crypto/ec/kecsign.h>
#include <dekaf2/time/duration/kbackoff.h>
#include <dekaf2/core/types/kscopeguard.h>
#include <vector>

DEKAF2_NAMESPACE_BEGIN

static constexpr KStringViewZ OpenID_Configuration = "/.well-known/openid-configuration";
static constexpr KDuration DefaultOpenIDTCPTimeout = chrono::seconds(30);
// the shortest time between two requests for keys - and between two key changes,
// which the lockless reading of the keys in KOpenIDProvider::Get() relies on
static constexpr KDuration MinOpenIDRefreshInterval = chrono::hours(1);
// the wait after the first request that brought no keys
static constexpr KDuration FirstOpenIDRetryInterval = chrono::seconds(5);

const KRSAKey KOpenIDKeys::s_EmptyKey;

//-----------------------------------------------------------------------------
KOpenIDKeys::WebKey::WebKey(const KJSON& parms)
//-----------------------------------------------------------------------------
: Algorithm ( kjson::GetStringRef(parms, "alg") )
, Digest    ( kjson::GetStringRef(parms, "x5t") )
, UseType   ( kjson::GetStringRef(parms, "use") )
{
	auto& sKeyType = kjson::GetStringRef(parms, "kty");

	if (sKeyType == "RSA")
	{
		RSAKey.Create(parms);
	}
	else if (sKeyType == "EC")
	{
		// P-256, P-384 and P-521, any other curve leaves the key empty
		ECKey.CreateFromJWK(parms);
	}
#if DEKAF2_HAS_ED25519
	else if (sKeyType == "OKP")
	{
		// Ed25519 only, any other curve leaves the key empty
		Ed25519Key.CreateFromJWK(parms);
	}
#endif

} // ctor

//-----------------------------------------------------------------------------
bool KOpenIDKeys::Validate(const KJSON& Keys) const
//-----------------------------------------------------------------------------
{
	if (Keys["keys"].empty())
	{
		return SetError("no keys found");
	}
	return true;

} // Validate

//-----------------------------------------------------------------------------
KOpenIDKeys::KOpenIDKeys (const KURL& URL)
//-----------------------------------------------------------------------------
{
	DEKAF2_TRY
	{
		if (URL.Protocol != url::KProtocol::HTTPS)
		{
			SetError(kFormat("key URL does not use HTTPS: {}", URL.Serialize()));
		}
		else
		{
			KJsonRestClient ProviderKeys(URL, true); // we have to verify the CERT!
			ProviderKeys.SetTimeout(DefaultOpenIDTCPTimeout);
			auto Keys = ProviderKeys.Get("").Request();

			if (Validate(Keys))
			{
				m_sPublished = Keys["keys"].dump();

				for (auto& it : Keys["keys"])
				{
					auto& sKeyType = kjson::GetStringRef(it, "kty");

					// accept RSA, EC (P-256, P-384, P-521), and OKP (Ed25519) keys
					if (sKeyType == "RSA" || sKeyType == "EC" || sKeyType == "OKP")
					{
#ifdef DEKAF2_WRAPPED_KJSON
						auto p = WebKeys.emplace(std::move(it["kid"].String()), WebKey(it));
#else
						auto p = WebKeys.emplace(std::move(it["kid"].get_ref<KString&>()), WebKey(it));
#endif
						if (p.second)
						{
							kDebug(2, "inserted {} {} {} key with ID {}",
								   sKeyType,
								   p.first->second.Algorithm,
								   p.first->second.UseType,
								   p.first->first);
						}
					}
				}
			}
		}
	}
	DEKAF2_CATCH (const KHTTPError& exc)
	{
		SetError(kFormat("{}: {}", URL.Serialize(), exc.message()));
	}
	DEKAF2_CATCH (const KJSON::exception& exc)
	{
		SetError(kFormat("OpenID provider keys '{}' returned invalid JSON: {}", URL.Serialize(), exc.what()));
	}

	if (WebKeys.empty() && !HasError())
	{
		SetError(kFormat("got no keys when polling provider {}", URL));
	}

} // ctor

//-----------------------------------------------------------------------------
KOpenIDKeys::KOpenIDKeys (const KJSON& jwks)
//-----------------------------------------------------------------------------
{
	if (!Validate(jwks))
	{
		return;
	}

	m_sPublished = jwks["keys"].dump();

	for (auto& it : jwks["keys"])
	{
		auto& sKeyType = kjson::GetStringRef(it, "kty");

		if (sKeyType == "RSA" || sKeyType == "EC" || sKeyType == "OKP")
		{
#ifdef DEKAF2_WRAPPED_KJSON
			auto sKid = it["kid"].String();
#else
			auto sKid = it["kid"].get<KString>();
#endif
			auto p = WebKeys.emplace(std::move(sKid), WebKey(it));

			if (p.second)
			{
				kDebug(2, "inserted {} {} {} key with ID {}",
					   sKeyType,
					   p.first->second.Algorithm,
					   p.first->second.UseType,
					   p.first->first);
			}
		}
	}

} // ctor

//-----------------------------------------------------------------------------
const KRSAKey& KOpenIDKeys::GetRSAKey(KStringView sKeyID, KStringView sAlgorithm, KStringView sKeyDigest, KStringView sUseType) const
//-----------------------------------------------------------------------------
{
	// search the key ID in our key storage
	auto it = WebKeys.find(sKeyID);

	if (it != WebKeys.end()                &&
		it->second.Algorithm == sAlgorithm &&
		it->second.Digest    == sKeyDigest &&
		it->second.UseType   == sUseType)
	{
		return it->second.RSAKey;
	}

	return s_EmptyKey;

} // GetPublicKey

//-----------------------------------------------------------------------------
bool KOpenIDKeys::VerifySignature(KStringView sKeyID, KStringView sAlgorithm, KStringView sKeyDigest,
                                  KStringView sData,  KStringView sSignature, KStringView sUseType,
                                  KString* psError) const
//-----------------------------------------------------------------------------
{
	// the reason of a failure goes to the caller only: the request threads of a
	// server verify with the same key set at the same time
	auto Fail = [psError](KStringView sReason)
	{
		if (psError)
		{
			*psError = sReason;
		}
		return false;
	};

	auto it = WebKeys.find(sKeyID);

	if (it == WebKeys.end()                 ||
		it->second.Algorithm != sAlgorithm  ||
		it->second.Digest    != sKeyDigest  ||
		it->second.UseType   != sUseType)
	{
		return Fail("no matching key");
	}

	const auto& wk = it->second;

	bool bVerified { false };

	// RSA algorithms
	if (sAlgorithm == "RS256")
	{
		KRSAVerify V(KRSAVerify::SHA256, sData);
		bVerified = V.Verify(wk.RSAKey, sSignature);
	}
	else if (sAlgorithm == "RS384")
	{
		KRSAVerify V(KRSAVerify::SHA384, sData);
		bVerified = V.Verify(wk.RSAKey, sSignature);
	}
	else if (sAlgorithm == "RS512")
	{
		KRSAVerify V(KRSAVerify::SHA512, sData);
		bVerified = V.Verify(wk.RSAKey, sSignature);
	}
	// ECDSA P-256, P-384 and P-521 - the key has to be on the curve of the algorithm
	else if (sAlgorithm == "ES256" || sAlgorithm == "ES384" || sAlgorithm == "ES512")
	{
		KECVerify V;
		bVerified = wk.ECKey.GetJWSAlgorithm() == sAlgorithm && V.Verify(wk.ECKey, sData, sSignature);
	}
#if DEKAF2_HAS_ED25519
	// Ed25519
	else if (sAlgorithm == "EdDSA")
	{
		KEd25519Verify V;
		bVerified = V.Verify(wk.Ed25519Key, sData, sSignature);
	}
#endif
	else
	{
		return Fail(kFormat("signature algorithm not supported: {}", sAlgorithm));
	}

	if (!bVerified)
	{
		return Fail("signature does not verify");
	}

	return true;

} // VerifySignature

//-----------------------------------------------------------------------------
bool KOpenIDProvider::Validate(const KJSON& Configuration, const KURL& URL, KStringView sScope) const
//-----------------------------------------------------------------------------
{
	kDebug(3, Configuration.dump(1, '\t'));

	// gcc 8 needs the explicit get()..
#ifdef DEKAF2_WRAPPED_KJSON
	if (Configuration["issuer"].String() != URL.Serialize())
#else
	if (Configuration["issuer"].get_ref<const KString&>() != URL.Serialize())
#endif
	{
		return SetError(kFormat("issuer ({}) does not match URL ({})",
#ifdef DEKAF2_WRAPPED_KJSON
								Configuration["issuer"].String(),
#else
								Configuration["issuer"].get_ref<const KString&>(),
#endif
								URL.Serialize()));
	}
	if (Configuration["authorization_endpoint"].empty())
	{
		return SetError("no authorization endpoint");
	}
	if (Configuration["jwks_uri"].empty())
	{
		return SetError("no JWK URI");
	}
	if (Configuration["response_types_supported"].empty())
	{
		return SetError("no response types");
	}
	if (Configuration["subject_types_supported"].empty())
	{
		return SetError("no subject types");
	}
	if (Configuration["id_token_signing_alg_values_supported"].empty())
	{
		return SetError("no token signing algorithms");
	}
	if (m_bMustSupportScope && !sScope.empty())
	{
		const auto& Scopes = Configuration["scopes_supported"];
		if (Scopes.empty())
		{
			return SetError("no scopes supported");
		}
		if (!kjson::Contains(Scopes, sScope))
		{
			return SetError(kFormat("scope '{}' not supported", sScope));
		}
	}
	return true;

} // Validate

//-----------------------------------------------------------------------------
void KOpenIDProvider::Load(KUnixTime Now) const
//-----------------------------------------------------------------------------
{
	// with m_Request->Mutex held

	m_Request->tLastRequest.store(Now.to_time_t(), std::memory_order_relaxed);

	// a request that leaves the provider without keys is followed by a wait that
	// grows with every such request (a named lambda, because C++11 needs a type
	// for KScopeGuard)
	auto namedLambdaGuard = [this, Now]() noexcept
	{
		if (m_Keys->Keys.empty())
		{
			auto Wait = KBackoff(FirstOpenIDRetryInterval, m_RetryInterval).GetWait(++m_Request->iWithoutKeys);
			m_Request->tRetry.store((Now + Wait).to_time_t(), std::memory_order_relaxed);
		}
		else
		{
			m_Request->iWithoutKeys = 0;
		}
	};
	auto GuardRetry = KScopeGuard<decltype(namedLambdaGuard)>(namedLambdaGuard);

	if (m_URL.Protocol != url::KProtocol::HTTPS)
	{
		SetError(kFormat("provider URL does not use HTTPS, but has to: {}", m_URL.Serialize()));
		return;
	}

	DEKAF2_TRY
	{
		kDebug(2, "polling OpenID provider {} for keys", m_URL);
		KJsonRestClient Provider(m_URL, true); // we have to verify the CERT!
		Provider.SetTimeout(DefaultOpenIDTCPTimeout);
		auto Configuration = Provider.Get(OpenID_Configuration).Request();

		// verify accuracy of information
		if (Validate(Configuration, m_URL, m_sScope))
		{
			// only query keys if valid data
			auto Keys = KOpenIDKeys(KURL(kjson::GetStringRef(Configuration, "jwks_uri")));

			if (!Keys.empty())
			{
				// recovered - a prior failure's error must not linger, or IsValid() stays false
				// (the error state of KErrorBase is cleared like it is set, from a const method)
				SetError(KErrorBase{});

				auto& sIssuer = kjson::GetStringRef(Configuration, "issuer");

				if (Keys == m_Keys->Keys && sIssuer == m_Keys->sIssuer)
				{
					// unchanged - the keys in memory stay, and with them their age
					kDebug(2, "keys of provider {} are unchanged", m_URL);
				}
				else if (Now < KUnixTime::from_time_t(m_Request->tLastChange.load(std::memory_order_relaxed)) + MinOpenIDRefreshInterval)
				{
					// a reader of Get() may still use the keys before the current ones
					kDebug(1, "keys of provider {} changed again within an hour, taking them at a later request", m_URL);
				}
				else
				{
					// the previous keys stay in memory until the next change, at least an
					// hour later - a reader of Get() may still use them
					m_DecayingKeys = std::move(m_Keys);
					m_Keys         = std::make_unique<KeysAndIssuer>(KeysAndIssuer { std::move(Keys), sIssuer } );
					// atomically switch to the new keys - release makes them visible to a
					// thread that loads the pointer with acquire in Get()
					m_CurrentKeys->store(m_Keys.get(), std::memory_order_release);
					m_Request->tLastChange.store(Now.to_time_t(), std::memory_order_relaxed);
					kDebug(2, "got {} valid keys from provider {}", m_Keys->Keys.size(), m_URL);
				}
			}
			else if (m_Keys->Keys.empty())
			{
				SetError(kFormat("got no keys when polling provider {}", m_URL));
			}
			else
			{
				kDebug(1, "got no keys when polling provider {}", m_URL);
			}
		}
	}
	DEKAF2_CATCH (const KHTTPError& exc)
	{
		if (!m_Keys->Keys.empty())
		{
			// there was an issue with the http connection to the SSO provider,
			// but as we have valid keys from a former connection just keep these
			kDebug(1, "cannot refresh SSO keys for {}, will continue to use old keys: {}", m_URL.Serialize(), exc.message());
			return;
		}

		SetError(kFormat("{}: {}", m_URL.Serialize(), exc.message()));
	}
	DEKAF2_CATCH (const KJSON::exception& exc)
	{
		// we protect Validate() with this catch
		if (!m_Keys->Keys.empty())
		{
			// there was an issue with the json response from the SSO provider,
			// but as we have valid keys from a former connection just keep these
			kDebug(1, "cannot refresh SSO keys for {}, will continue to use old keys: {}", m_URL.Serialize(), exc.what());
			return;
		}

		SetError(kFormat("OpenID provider '{}' returned invalid JSON: {}", m_URL.Serialize(), exc.what()));
	}

} // Load

//-----------------------------------------------------------------------------
void KOpenIDProvider::Refresh(KUnixTime Now)
//-----------------------------------------------------------------------------
{
	if (!m_Request || m_URL.empty())
	{
		// a provider with a fixed set of keys, or a default constructed one
		return;
	}

	// another thread asks the provider right now - it brings the new keys
	std::unique_lock<std::mutex> Lock(m_Request->Mutex, std::try_to_lock);

	if (!Lock.owns_lock())
	{
		return;
	}

	// While we have no usable key set yet (e.g. the IdP was unreachable at
	// startup) retry far more often than the normal refresh interval, so we
	// recover within minutes instead of after a full day - Load() sets the time
	// of the next retry. Once we hold valid keys we use the long interval, which
	// also preserves the lockless decaying-keys invariant (Load() spaces key
	// changes >= one hour apart, and there are never live keys to decay while we
	// are in the short-retry state).
	auto tNext = m_Keys->Keys.empty()
		? KUnixTime::from_time_t(m_Request->tRetry.load(std::memory_order_relaxed))
		: KUnixTime::from_time_t(m_Request->tLastRequest.load(std::memory_order_relaxed)) + m_RefreshInterval;

	if (Now < tNext)
	{
		return;
	}

	Load(Now);

} // Refresh

//-----------------------------------------------------------------------------
bool KOpenIDProvider::LoadOnDemand(KUnixTime Now, bool bForUnknownKey) const
//-----------------------------------------------------------------------------
{
	if (!m_Request || m_URL.empty())
	{
		// a provider with a fixed set of keys, or a default constructed one
		return false;
	}

	auto WithinOf = [Now](const std::atomic<std::time_t>& tWhen, KDuration Interval)
	{
		return Now < KUnixTime::from_time_t(tWhen.load(std::memory_order_relaxed)) + Interval;
	};

	auto TooEarly = [&]()
	{
		if (bForUnknownKey)
		{
			// Once an hour for such tokens, however many arrive, and only if the keys in
			// memory are at least an hour old - the readers of Get() rely on the previous
			// keys staying for an hour. The regular requests of Refresh() do not count
			return WithinOf(m_Request->tLastUnknownKey, MinOpenIDRefreshInterval) ||
			       WithinOf(m_Request->tLastChange,     MinOpenIDRefreshInterval);
		}

		// without keys every request is an attempt to get them - no more often than
		// Refresh() retries, and only while there are none
		return WithinOf(m_Request->tRetry, KDuration::zero()) || !Get().Keys.empty();
	};

	// the test without the lock keeps a flood of such tokens off the mutex
	if (TooEarly())
	{
		return false;
	}

	// another thread asks the provider right now - it brings the new keys, if any
	std::unique_lock<std::mutex> Lock(m_Request->Mutex, std::try_to_lock);

	if (!Lock.owns_lock() || TooEarly())
	{
		return false;
	}

	if (bForUnknownKey)
	{
		kDebug(1, "a token names a key that {} did not publish before, asking for new keys", m_URL);
		m_Request->tLastUnknownKey.store(Now.to_time_t(), std::memory_order_relaxed);
	}
	else
	{
		kDebug(1, "a token arrived, but there are no keys from {} yet, asking for them", m_URL);
	}

	Load(Now);

	return true;

} // LoadOnDemand

//-----------------------------------------------------------------------------
bool KOpenIDProvider::RefreshForUnknownKey(KUnixTime Now) const
//-----------------------------------------------------------------------------
{
	return LoadOnDemand(Now, true);

} // RefreshForUnknownKey

//-----------------------------------------------------------------------------
bool KOpenIDProvider::RefreshForMissingKeys(KUnixTime Now) const
//-----------------------------------------------------------------------------
{
	return LoadOnDemand(Now, false);

} // RefreshForMissingKeys

//-----------------------------------------------------------------------------
KOpenIDProvider::KOpenIDProvider (KURL URL, KStringView sScope, KDuration RefreshInterval, bool bMustSupportScope/*=true*/)
//-----------------------------------------------------------------------------
: m_sScope(sScope)
, m_bMustSupportScope(bMustSupportScope)
, m_URL(std::move(URL))
, m_RefreshInterval(RefreshInterval)
{
	m_URL.Query.clear();
	m_URL.Fragment.clear();

	if (m_RefreshInterval < MinOpenIDRefreshInterval)
	{
		// we need a refresh interval of at least an hour to make sure all users have finished
		// evaluating against an old set of Keys, as we do lockless access on the Keys and only
		// move them out to a single decaying stage (which means that after one refresh interval,
		// access on them is UB)
		kDebug(1, "refresh interval lower than one hour, changing to hourly, daily is recommended");
		m_RefreshInterval = MinOpenIDRefreshInterval;
	}

	// an empty set until the provider answers
	m_Keys        = std::make_unique<KeysAndIssuer>();
	m_CurrentKeys = std::make_unique<std::atomic<KeysAndIssuer*>>(m_Keys.get());
	m_Request     = std::make_unique<RequestState>();

	Refresh();

} // ctor

//-----------------------------------------------------------------------------
KOpenIDProvider::KOpenIDProvider (KOpenIDKeys Keys, KString sIssuer)
//-----------------------------------------------------------------------------
{
	if (!Keys.IsValid())
	{
		SetError(kFormat("invalid keys for issuer {}: {}", sIssuer, Keys.Error()));
	}
	else if (Keys.empty())
	{
		SetError(kFormat("no keys for issuer {}", sIssuer));
	}

	m_Keys        = std::make_unique<KeysAndIssuer>(KeysAndIssuer { std::move(Keys), std::move(sIssuer) });
	m_CurrentKeys = std::make_unique<std::atomic<KeysAndIssuer*>>(m_Keys.get());

} // ctor

const KOpenIDProvider::KeysAndIssuer KOpenIDProvider::s_EmptyKeys {};

//-----------------------------------------------------------------------------
void KJWT::ClearJSON()
//-----------------------------------------------------------------------------
{
	Header = KJSON{};
	Payload = KJSON{};

} // ClearJSON

//-----------------------------------------------------------------------------
bool KJWT::SetError(KStringView sError)
//-----------------------------------------------------------------------------
{
	// the user from the payload is part of the message - read it before the payload is cleared
	auto sMessage = kFormat("{}sub {}: {}", m_bSignatureIsValid ? "" : "bad sig for ", GetUser(), sError);

	ClearJSON();

	return KErrorBase::SetError(sMessage);

} // SetError

//-----------------------------------------------------------------------------
bool KJWT::Validate(KStringView sIssuer, KStringView sScope, KStringView sExpectedAudience, KStringView sExpectedTokenUse, KDuration tClockLeeway)
//-----------------------------------------------------------------------------
{
	kDebug(3, Payload.dump(1, '\t'));

	// gcc 8 needs the explicit get()..
#ifdef DEKAF2_WRAPPED_KJSON
	if (Payload["iss"].String() != sIssuer)
#else
	if (Payload["iss"].get_ref<const KString&>() != sIssuer)
#endif
	{
		return SetError(kFormat("Payload issuer {} does not match Provider issuer {}",
#ifdef DEKAF2_WRAPPED_KJSON
								Payload["iss"].String(),
#else
								Payload["iss"].get_ref<const KString&>(),
#endif
								sIssuer));
	}

	// audience binding: opt-in (empty = no constraint, so existing callers and
	// tokens validated without an expected audience are unaffected)
	if (!AudienceMatches(Payload, sExpectedAudience))
	{
		return SetError(kFormat("token audience does not satisfy expected audience '{}'", sExpectedAudience));
	}

	// token type binding: opt-in (empty = no constraint, so existing callers are
	// unaffected). See TokenUseMatches() for the exact rule - in short, a token whose
	// token_use claim is PRESENT and differs is rejected, which blocks presenting an
	// OIDC id_token (token_use=="id", same issuer and same aud=client_id as the access
	// token) as a bearer access token at a resource-server endpoint.
	if (!TokenUseMatches(Payload, sExpectedTokenUse))
	{
		return SetError(kFormat("token use does not satisfy expected token_use '{}'", sExpectedTokenUse));
	}

	if (!sScope.empty())
	{
		const auto& Scopes = Payload["scope"];
		if (Scopes.empty())
		{
			return SetError("no scopes supported");
		}

		bool bScopeIsValid = false;
		auto ScopeList     = sScope.Split (",");
		for (auto sScopeName : ScopeList)
		{
			if (kjson::Contains(Scopes, sScopeName))
			{
				bScopeIsValid = true;
				break;
			}
		}

		if (!bScopeIsValid)
		{
			KString sScopes;
			for (const auto& Scope : Scopes)
			{
				if (!sScopes.empty())
				{
					sScopes += ',';
				}
#ifdef DEKAF2_WRAPPED_KJSON
				sScopes += Scope.String();
#else
				sScopes += Scope.get_ref<const KString&>();
#endif
			}
			return SetError(kFormat("scope '{}' not supported, known scopes: '{}'", sScope, sScopes));
		}
	}

	auto now = KUnixTime::now();

	auto tNBF = KUnixTime::from_time_t(kjson::GetInt(Payload, "nbf"));

	if (tNBF > (now + tClockLeeway))
	{
		return SetError(kFormat("token will be valid in {} seconds", (tNBF - now).seconds().count()));
	}

	KUnixTime tExp = KUnixTime::from_time_t(kjson::GetInt(Payload, "exp"));

	if (tExp < (now - tClockLeeway))
	{
		return SetError(kFormat("token has expired {} seconds ago", (now - tExp).seconds().count()));
	}

	return true;

} // Validate

//-----------------------------------------------------------------------------
bool KJWT::AudienceMatches(const KJSON& Payload, KStringView sExpectedAudience)
//-----------------------------------------------------------------------------
{
	// An empty expected audience means "do not constrain the audience". This is
	// the default for Check()/Validate(), so existing callers keep behaving
	// exactly as before. Audience binding is strictly opt-in.
	if (sExpectedAudience.empty())
	{
		return true;
	}

	// RFC 7519: "aud" is either a single case-sensitive string, or an array of
	// such strings -
	// the array matches if it contains the expected value.
	const KString& sAudience = kjson::GetStringRef(Payload, "aud");

	if (!sAudience.empty())
	{
		return sAudience == sExpectedAudience;
	}

	return kjson::Contains(kjson::GetArray(Payload, "aud"), sExpectedAudience);

} // AudienceMatches

//-----------------------------------------------------------------------------
bool KJWT::TokenUseMatches(const KJSON& Payload, KStringView sExpectedTokenUse)
//-----------------------------------------------------------------------------
{
	// An empty expected token use means "do not constrain". This is the default for
	// Check()/Validate(), so existing callers keep behaving exactly as before: token
	// type binding is strictly opt-in.
	if (sExpectedTokenUse.empty())
	{
		return true;
	}

	const KString& sTokenUse = kjson::GetStringRef(Payload, "token_use");

	// A token that OMITS the token_use claim is accepted.
	// Comparison is case-sensitive.
	return sTokenUse.empty() || sTokenUse == sExpectedTokenUse;

} // TokenUseMatches

//-----------------------------------------------------------------------------
bool KJWT::Check(KStringView sBase64Token, const KOpenIDProviderList& Providers, KStringView sScope, KStringView sExpectedAudience, KStringView sExpectedTokenUse, KDuration tClockLeeway)
//-----------------------------------------------------------------------------
{
	// a KJWT may check one token after the other - nothing of an earlier verdict may stay
	ClearError();
	m_bSignatureIsValid = false;

	sBase64Token.TrimLeft();
	sBase64Token.remove_prefix("Bearer ") || sBase64Token.remove_prefix("bearer ");

	auto Part = sBase64Token.Split('.');

	if (Part.size() != 3)
	{
		return SetError(kFormat("wrong part count in token string, expected 3 parts, got {}: {}", Part.size(), sBase64Token));
	}

	if (Providers.empty())
	{
		return SetError("no providers");
	}

	DEKAF2_TRY
	{
		kjson::Parse(Header, KBase64Url::Decode(Part[0]));

		if  (Header["typ"] != "JWT")
		{
#ifdef DEKAF2_WRAPPED_KJSON
			return SetError(kFormat("not a JWT header: {}", Header["typ"].String()));
#else
			return SetError(kFormat("not a JWT header: {}", Header["typ"].get_ref<const KString&>()));
#endif
		}

		kjson::Parse(Payload, KBase64Url::Decode(Part[1]));

#ifdef DEKAF2_WRAPPED_KJSON
		const KString& sAlgorithm = Header["alg"].String();
		const KString& sKeyID     = Header["kid"].String();
		const KString& sKeyDigest = Header["x5t"].String();
#else
		const KString& sAlgorithm = Header["alg"].get_ref<const KString&>();
		const KString& sKeyID     = Header["kid"].get_ref<const KString&>();
		const KString& sKeyDigest = Header["x5t"].get_ref<const KString&>();
#endif
		// Per JWS (RFC 7515) the signature covers the base64url-encoded
		// header and payload joined by '.'.  Part[0] and Part[1] are
		// contiguous views into the original token, so we can span
		// from the start of Part[0] to the end of Part[1] to get
		// "base64url(header).base64url(payload)" without copying.
		KStringView sSignedData(Part[0].data(), static_cast<std::size_t>(Part[1].data() + Part[1].size() - Part[0].data()));
		KString     sSignature = KBase64Url::Decode(Part[2]);

		// The loop only notes why a provider rejected the token: SetError() clears
		// Header and Payload, and sAlgorithm, sKeyID and sKeyDigest point into Header
		KString sReason;

		auto Verify = [&](const KOpenIDProvider::KeysAndIssuer& KeysAndIssuer)
		{
			return KeysAndIssuer.Keys.VerifySignature(sKeyID, sAlgorithm, sKeyDigest,
			                                          sSignedData, sSignature, "sig", &sReason);
		};

		for (auto& Provider : Providers)
		{
			// the published keys - not the error state of the provider, which a
			// Refresh() on another thread may change at this moment
			auto* pKeysAndIssuer = &Provider.Get();

			if (pKeysAndIssuer->Keys.empty())
			{
				// no keys yet, e.g. the provider was unreachable at the start: ask it, no
				// more often than its retry interval, and take what another thread got
				Provider.RefreshForMissingKeys();
				pKeysAndIssuer = &Provider.Get();

				if (pKeysAndIssuer->Keys.empty())
				{
					sReason = "provider has no keys";
					// try the next provider ..
					continue;
				}
			}

			if (!Verify(*pKeysAndIssuer))
			{
				// a token of this issuer with a key it did not publish before - the issuer
				// may have changed its key: ask it (at most once an hour) and verify again
				if (pKeysAndIssuer->Keys.contains(sKeyID)                                 ||
				    kjson::GetStringRef(Payload, "iss") != pKeysAndIssuer->sIssuer        ||
				    !Provider.RefreshForUnknownKey())
				{
					// try the next provider ..
					continue;
				}

				pKeysAndIssuer = &Provider.Get();

				if (!Verify(*pKeysAndIssuer))
				{
					// try the next provider ..
					continue;
				}
			}

			// mark that the token itself is from the right issuer (so that we could
			// e.g. read the sub-field or any other)
			m_bSignatureIsValid = true;

			// exit here if we cannot validate
			return Validate(pKeysAndIssuer->sIssuer, sScope, sExpectedAudience, sExpectedTokenUse, tClockLeeway);
		}

		return SetError(sReason);
	}
	DEKAF2_CATCH (const KJSON::exception& exc)
	{
		SetError(kFormat("invalid JSON: {}", exc.what()));
 	}

	return false;

} // Check

//-----------------------------------------------------------------------------
const KString& KJWT::GetUser() const
//-----------------------------------------------------------------------------
{
	const auto& sMaybe = kjson::GetStringRef(Payload, "sub");

	if (!m_bSignatureIsValid)
	{
		static const KString s_sEmpty;

		if (sMaybe.size() < 40)
		{
			for (auto ch : sMaybe)
			{
				if (!KASCII::kIsAlNum(ch))
				{
					if (ch != '@' && ch != '.' && ch != '_' && ch != '-')
					{
						return s_sEmpty;
					}
				}
			}
		}
	}

	return sMaybe;

} // GetUser

//-----------------------------------------------------------------------------
void KJWT::clear()
//-----------------------------------------------------------------------------
{
	*this = KJWT();

} // clear


#ifndef DEKAF2_IS_WINDOWS
static_assert(!std::is_nothrow_move_constructible<KErrorBase>::value ||
               std::is_nothrow_move_constructible<KOpenIDKeys>::value,
              "KOpenIDKeys is intended to be nothrow move constructible, but is not!");

// gcc 8.3.1 does not support atomics ptrs noexcept move construction, so we drop this
// test in case..
static_assert(!std::is_nothrow_move_constructible<std::atomic<void*>>::value ||
              !std::is_nothrow_move_constructible<KErrorBase>::value ||
               std::is_nothrow_move_constructible<KOpenIDProvider>::value,
              "KOpenIDProvider is intended to be nothrow move constructible, but is not!");
#endif

static_assert(!std::is_nothrow_move_constructible<KErrorBase>::value ||
               std::is_nothrow_move_constructible<KJWT>::value,
              "KJWT is intended to be nothrow move constructible, but is not!");

DEKAF2_NAMESPACE_END
