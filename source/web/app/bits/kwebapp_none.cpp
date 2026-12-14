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


#include <dekaf2/web/app/bits/kwebapp_platform.h>

#if !DEKAF2_HAS_WEBVIEW

// The platform of a build without the webview: no window, no desktop. Every
// function is a no-op and returns false or an empty result.

#include <dekaf2/system/os/ksystem.h>
#include <algorithm>

DEKAF2_NAMESPACE_BEGIN

namespace kwebapp {

//-----------------------------------------------------------------------------
bool IsMainThread()
//-----------------------------------------------------------------------------
{
	// there is no UI thread to hand a call to: KWebApp makes it where it is
	return true;

} // IsMainThread

//-----------------------------------------------------------------------------
bool IsBundled()
//-----------------------------------------------------------------------------
{
	return false;

} // IsBundled

//-----------------------------------------------------------------------------
bool OpenExternal(KStringView)
//-----------------------------------------------------------------------------
{
	return false;

} // OpenExternal

//-----------------------------------------------------------------------------
bool Notify(KStringView, KStringView, KStringView, KStringView)
//-----------------------------------------------------------------------------
{
	return false;

} // Notify

//-----------------------------------------------------------------------------
bool WatchNotifications(std::function<void(KStringView sTag)>)
//-----------------------------------------------------------------------------
{
	return false;

} // WatchNotifications

//-----------------------------------------------------------------------------
std::vector<KString> OpenFileDialog(void*, KStringView, const std::vector<KString>&, bool, bool)
//-----------------------------------------------------------------------------
{
	return {};

} // OpenFileDialog

//-----------------------------------------------------------------------------
KString SaveFileDialog(void*, KStringView, KStringView, const std::vector<KString>&)
//-----------------------------------------------------------------------------
{
	return {};

} // SaveFileDialog

//-----------------------------------------------------------------------------
void SetMenu(void*, KStringView, const KJSON&, bool, std::function<KString(KStringView sID)>,
             std::function<void(KStringView sAction)>, std::function<void()>)
//-----------------------------------------------------------------------------
{
} // SetMenu

//-----------------------------------------------------------------------------
std::vector<KString> PreferredLanguages()
//-----------------------------------------------------------------------------
{
	// the POSIX locale variables, in their order of precedence: LANGUAGE is a
	// colon separated list, the others one locale like "de_DE.UTF-8"
	std::vector<KString> Languages;

	auto Add = [&Languages](KStringView sLocale)
	{
		// "de_DE.UTF-8@euro" -> "de-DE", and the C locales are no language
		sLocale = sLocale.substr(0, sLocale.find_first_of(".@"));

		if (sLocale.empty() || sLocale == "C" || sLocale == "POSIX")
		{
			return;
		}

		KString sTag(sLocale);
		sTag.Replace('_', '-');

		if (std::find(Languages.begin(), Languages.end(), sTag) == Languages.end())
		{
			Languages.push_back(std::move(sTag));
		}
	};

	for (auto sPart : kGetEnv("LANGUAGE").Split(":"))
	{
		Add(sPart);
	}

	for (auto sVar : { "LC_ALL", "LC_MESSAGES", "LANG" })
	{
		Add(kGetEnv(sVar));
	}

	return Languages;

} // PreferredLanguages

//-----------------------------------------------------------------------------
bool GetWindowFrame(void*, WindowFrame&)
//-----------------------------------------------------------------------------
{
	return false;

} // GetWindowFrame

//-----------------------------------------------------------------------------
void SetWindowFrame(void*, const WindowFrame&)
//-----------------------------------------------------------------------------
{
} // SetWindowFrame

//-----------------------------------------------------------------------------
void WatchWindowFrame(void*, std::function<void(const WindowFrame&)>)
//-----------------------------------------------------------------------------
{
} // WatchWindowFrame

//-----------------------------------------------------------------------------
void UnwatchWindowFrame()
//-----------------------------------------------------------------------------
{
} // UnwatchWindowFrame

//-----------------------------------------------------------------------------
bool ActivateProcess(int64_t)
//-----------------------------------------------------------------------------
{
	return false;

} // ActivateProcess

//-----------------------------------------------------------------------------
bool ActivateWindow(void*)
//-----------------------------------------------------------------------------
{
	return false;

} // ActivateWindow

//-----------------------------------------------------------------------------
bool AllowMediaCapture(void*)
//-----------------------------------------------------------------------------
{
	return false;

} // AllowMediaCapture

//-----------------------------------------------------------------------------
bool SetBackgroundActivity(void*, bool)
//-----------------------------------------------------------------------------
{
	return false;

} // SetBackgroundActivity

//-----------------------------------------------------------------------------
bool Confirm(void*, KStringView, KStringView, KStringView, KStringView)
//-----------------------------------------------------------------------------
{
	return false;

} // Confirm

//-----------------------------------------------------------------------------
void SetBadge(KStringView)
//-----------------------------------------------------------------------------
{
} // SetBadge

//-----------------------------------------------------------------------------
int64_t RequestAttention(void*, bool)
//-----------------------------------------------------------------------------
{
	return 0;

} // RequestAttention

//-----------------------------------------------------------------------------
void CancelAttention(void*, int64_t)
//-----------------------------------------------------------------------------
{
} // CancelAttention

//-----------------------------------------------------------------------------
bool SetTrayIcon(void*, KStringView, KStringView, const KJSON&, std::function<void(KStringView sAction)>)
//-----------------------------------------------------------------------------
{
	return false;

} // SetTrayIcon

//-----------------------------------------------------------------------------
bool UpdateTrayIcon(KStringView)
//-----------------------------------------------------------------------------
{
	return false;

} // UpdateTrayIcon

//-----------------------------------------------------------------------------
void RemoveTrayIcon()
//-----------------------------------------------------------------------------
{
} // RemoveTrayIcon

//-----------------------------------------------------------------------------
bool SetNavigationPolicy(void*, NavigationPolicy)
//-----------------------------------------------------------------------------
{
	return false;

} // SetNavigationPolicy

//-----------------------------------------------------------------------------
void ClearNavigationPolicy()
//-----------------------------------------------------------------------------
{
} // ClearNavigationPolicy

//-----------------------------------------------------------------------------
bool SetHideOnClose(void*, bool)
//-----------------------------------------------------------------------------
{
	return false;

} // SetHideOnClose

//-----------------------------------------------------------------------------
void HideWindow(void*)
//-----------------------------------------------------------------------------
{
} // HideWindow

//-----------------------------------------------------------------------------
bool IsWindowVisible(void*)
//-----------------------------------------------------------------------------
{
	return false;

} // IsWindowVisible

//-----------------------------------------------------------------------------
void WatchApplication(void*, std::function<void()>)
//-----------------------------------------------------------------------------
{
} // WatchApplication

//-----------------------------------------------------------------------------
void ClearWebCache(std::function<void()> Done)
//-----------------------------------------------------------------------------
{
	// no webview, no cache: done
	if (Done)
	{
		Done();
	}

} // ClearWebCache

} // namespace kwebapp

DEKAF2_NAMESPACE_END

#endif // !DEKAF2_HAS_WEBVIEW
