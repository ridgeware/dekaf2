#include "catch.hpp"

#include <dekaf2/system/os/ksecretstore.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/format/kformat.h>
#include <dekaf2/system/os/ksystem.h>
#include <dekaf2/time/clock/ktime.h>
#include <algorithm>

using namespace dekaf2;

TEST_CASE("KSecretStore")
{
	SECTION("input that cannot be used")
	{
		// refused before the store is asked, so it needs no store
		KSecretStore Store("dekaf2-utests");

		CHECK_FALSE ( Store.Save("", "value") );
		CHECK ( Store.GetLastErrorCode() == KSecretStore::InvalidInput );
		CHECK_FALSE ( Store.GetLastError().empty() );

		CHECK_FALSE ( Store.Save("two\nlines", "value") );
		CHECK ( Store.GetLastErrorCode() == KSecretStore::InvalidInput );

		CHECK_FALSE ( Store.Save(KStringView("a\0b", 3), "value") );
		CHECK ( Store.GetLastErrorCode() == KSecretStore::InvalidInput );

		CHECK_FALSE ( Store.Save("key", KStringView("a\0b", 3)) );
		CHECK ( Store.GetLastErrorCode() == KSecretStore::InvalidInput );

		// not UTF-8
		CHECK_FALSE ( Store.Save("key", "a\xff\xfe" "b") );
		CHECK ( Store.GetLastErrorCode() == KSecretStore::InvalidInput );

		KString sValue;
		CHECK_FALSE ( Store.Load("", sValue) );
		CHECK ( Store.GetLastErrorCode() == KSecretStore::InvalidInput );

		CHECK_FALSE ( Store.Delete("") );
		CHECK ( Store.GetLastErrorCode() == KSecretStore::InvalidInput );

		KSecretStore NoService("");
		CHECK_FALSE ( NoService.Save("key", "value") );
		CHECK ( NoService.GetLastErrorCode() == KSecretStore::InvalidInput );
		CHECK ( NoService.List().empty() );
		CHECK ( NoService.GetLastErrorCode() == KSecretStore::InvalidInput );

		KSecretStore TwoLines("two\nlines");
		CHECK_FALSE ( TwoLines.Save("key", "value") );
		CHECK ( TwoLines.GetLastErrorCode() == KSecretStore::InvalidInput );
	}

	SECTION("store, read, list and remove")
	{
		// A service of its own for every run: a secret that an earlier run left behind
		// belongs to another build of this program, and macOS would ask the user
		// before it lets this one touch it.
		KSecretStore Store(kFormat("dekaf2-utests-{}-{}", kGetPid(), KUnixTime::now().to_time_t()));

		if (!Store.Save("first key", "first value"))
		{
			// a session without a store that can be used, like a Linux server
			// without a secret service: nothing to test here
			auto iCode = Store.GetLastErrorCode();
			INFO ( Store.GetLastError() );
			CHECK ( (iCode == KSecretStore::NoStore || iCode == KSecretStore::Locked) );
			return;
		}

		CHECK_FALSE ( Store.HasError() );

		KString sValue;
		CHECK ( Store.Load("first key", sValue) );
		CHECK ( sValue == "first value" );
		CHECK ( Store.Load("first key") == "first value" );

		// a second save replaces the value
		CHECK ( Store.Save("first key", "second value") );
		CHECK ( Store.Load("first key") == "second value" );

		// no such secret
		sValue = "untouched";
		CHECK_FALSE ( Store.Load("no such key", sValue) );
		CHECK ( Store.GetLastErrorCode() == KSecretStore::NotFound );
		CHECK ( sValue == "untouched" );
		CHECK ( Store.Load("no such key").empty() );

		// the next call clears the error
		CHECK ( Store.Load("first key", sValue) );
		CHECK_FALSE ( Store.HasError() );

		// keys and values are UTF-8, a value may be empty and may end with a line break
		CHECK ( Store.Save("schlüssel für größen", "gehäuse 日本語 €") );
		CHECK ( Store.Load("schlüssel für größen") == "gehäuse 日本語 €" );

		CHECK ( Store.Save("empty", "") );
		sValue = "untouched";
		CHECK ( Store.Load("empty", sValue) );
		CHECK ( sValue.empty() );

		CHECK ( Store.Save("lines", "one\ntwo\n") );
		CHECK ( Store.Load("lines") == "one\ntwo\n" );

		auto Keys = Store.List();
		CHECK_FALSE ( Store.HasError() );
		std::sort(Keys.begin(), Keys.end());
		std::vector<KString> Expected { "empty", "first key", "lines", "schlüssel für größen" };
		CHECK ( Keys == Expected );

		// another service does not see them
		KSecretStore Other(kFormat("{}-other", Store.GetService()));
		CHECK ( Other.List().empty() );
		CHECK_FALSE ( Other.HasError() );
		CHECK_FALSE ( Other.Load("first key", sValue) );
		CHECK ( Other.GetLastErrorCode() == KSecretStore::NotFound );

		CHECK ( Store.Delete("first key") );
		CHECK_FALSE ( Store.Load("first key", sValue) );
		CHECK ( Store.GetLastErrorCode() == KSecretStore::NotFound );

		// removing what is not there is no error
		CHECK ( Store.Delete("first key") );
		CHECK_FALSE ( Store.HasError() );

		CHECK ( Store.Delete("schlüssel für größen") );
		CHECK ( Store.Delete("empty") );
		CHECK ( Store.Delete("lines") );
		CHECK ( Store.List().empty() );
		CHECK_FALSE ( Store.HasError() );
	}

	SECTION("system scope")
	{
		// a service of its own for every run, with characters that need encoding in a file name
		KSecretStore Store(kFormat("dekaf2 utests {}.{}", kGetPid(), KUnixTime::now().to_time_t()), KSecretStore::Scope::System);

		CHECK ( Store.GetScope() == KSecretStore::Scope::System );
		CHECK ( KSecretStore("dekaf2-utests").GetScope() == KSecretStore::Scope::User );

		if (!Store.Save("first key", "first value"))
		{
			// only root, on Windows an elevated process, can use the system scope,
			// and on Linux it needs systemd-creds: nothing to test here
			auto iCode = Store.GetLastErrorCode();
			INFO ( Store.GetLastError() );
			CHECK ( (iCode == KSecretStore::AccessDenied || iCode == KSecretStore::NoStore) );
			return;
		}

		KString sValue;
		CHECK ( Store.Load("first key", sValue) );
		CHECK ( sValue == "first value" );

		// a second save replaces the value
		CHECK ( Store.Save("first key", "second value") );
		CHECK ( Store.Load("first key") == "second value" );

		// no such secret
		sValue = "untouched";
		CHECK_FALSE ( Store.Load("no such key", sValue) );
		CHECK ( Store.GetLastErrorCode() == KSecretStore::NotFound );
		CHECK ( sValue == "untouched" );

		// a key is no path and may have any characters
		CHECK ( Store.Save("../schlüssel/für.größen", "gehäuse 日本語 €") );
		CHECK ( Store.Load("../schlüssel/für.größen") == "gehäuse 日本語 €" );

		CHECK ( Store.Save("empty", "") );
		sValue = "untouched";
		CHECK ( Store.Load("empty", sValue) );
		CHECK ( sValue.empty() );

		CHECK ( Store.Save("lines", "one\ntwo\n") );
		CHECK ( Store.Load("lines") == "one\ntwo\n" );

#ifdef DEKAF2_IS_WINDOWS
		// a key that is too long for the name of a registry value
		CHECK_FALSE ( Store.Save(KString(20000, 'x'), "value") );
		CHECK ( Store.GetLastErrorCode() == KSecretStore::InvalidInput );
#else
		// a key whose file name would be too long
		CHECK_FALSE ( Store.Save(KString(300, 'x'), "value") );
		CHECK ( Store.GetLastErrorCode() == KSecretStore::InvalidInput );
#endif

		auto Keys = Store.List();
		CHECK_FALSE ( Store.HasError() );
		std::sort(Keys.begin(), Keys.end());
		std::vector<KString> Expected { "../schlüssel/für.größen", "empty", "first key", "lines" };
		CHECK ( Keys == Expected );

		// other services do not see them, also one whose name starts with this one
		KSecretStore Other(kFormat("{}.other", Store.GetService()), KSecretStore::Scope::System);
		CHECK ( Other.List().empty() );
		CHECK_FALSE ( Other.HasError() );
		CHECK_FALSE ( Other.Load("first key", sValue) );
		CHECK ( Other.GetLastErrorCode() == KSecretStore::NotFound );
		CHECK ( Other.Save("first key", "of the other") );
		CHECK ( Store.Load("first key") == "second value" );
		CHECK ( Store.List().size() == 4 );
		CHECK ( Other.List() == std::vector<KString>{ "first key" } );
		CHECK ( Other.Delete("first key") );

		// neither does the user scope
		KSecretStore User(Store.GetService());
		CHECK_FALSE ( User.Load("first key", sValue) );

		CHECK ( Store.Delete("first key") );
		CHECK_FALSE ( Store.Load("first key", sValue) );
		CHECK ( Store.GetLastErrorCode() == KSecretStore::NotFound );

		// removing what is not there is no error
		CHECK ( Store.Delete("first key") );
		CHECK_FALSE ( Store.HasError() );

		CHECK ( Store.Delete("../schlüssel/für.größen") );
		CHECK ( Store.Delete("empty") );
		CHECK ( Store.Delete("lines") );
		CHECK ( Store.List().empty() );
		CHECK_FALSE ( Store.HasError() );
	}
}
