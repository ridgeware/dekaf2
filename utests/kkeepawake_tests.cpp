#include "catch.hpp"

#include <dekaf2/system/os/kkeepawake.h>
#include <dekaf2/system/os/ksystem.h>
#include <dekaf2/core/strings/kstring.h>
#include <dekaf2/core/format/kformat.h>
#include <utility>

using namespace dekaf2;

namespace {

#ifdef DEKAF2_IS_MACOS
// true if the power management lists an assertion with this reason
bool IsListed(KStringView sReason)
{
	KString sOutput;
	kSystem("pmset -g assertions", sOutput);

	return sOutput.contains(sReason);
}
#endif

} // end of anonymous namespace

TEST_CASE("KKeepAwake")
{
	SECTION("an object without a lock")
	{
		KKeepAwake Awake;

		CHECK_FALSE ( Awake.IsActive() );
		CHECK_FALSE ( Awake.HasError() );

		Awake.Release();
		CHECK_FALSE ( Awake.IsActive() );
		CHECK_FALSE ( Awake.HasError() );
	}

	SECTION("acquire and release")
	{
		// a reason of its own for every run
		auto sReason = kFormat("dekaf2 utests {}", kGetPid());

		KKeepAwake Awake(sReason);

		if (!Awake.IsActive())
		{
			// Linux without systemd-inhibit or without logind, as in a container,
			// or a user to whom logind does not grant the lock: nothing to test here
			auto iCode = Awake.GetLastErrorCode();
			INFO  ( Awake.GetLastError() );
			CHECK ( (iCode == KKeepAwake::NotSupported || iCode == KKeepAwake::AccessDenied) );
			return;
		}

		CHECK_FALSE ( Awake.HasError() );
#ifdef DEKAF2_IS_MACOS
		CHECK ( IsListed(sReason) );
#endif

		// the lock moves with the object
		KKeepAwake Moved(std::move(Awake));
		CHECK ( Moved.IsActive() );
		CHECK_FALSE ( Awake.IsActive() );

		// a second lock at the same time
		auto sSecondReason = kFormat("{} second", sReason);
		KKeepAwake Second;
		CHECK ( Second.Acquire(sSecondReason) );
		CHECK ( Second.IsActive() );
		CHECK ( Moved.IsActive() );

		Moved.Release();
		CHECK_FALSE ( Moved.IsActive() );
#ifdef DEKAF2_IS_MACOS
		// only the second is left
		CHECK ( IsListed(sSecondReason) );
#endif

		// releasing what is not held is no error
		Moved.Release();
		CHECK_FALSE ( Moved.HasError() );

		// a second acquire replaces the lock
		CHECK ( Second.Acquire(sReason) );
		CHECK ( Second.IsActive() );
#ifdef DEKAF2_IS_MACOS
		CHECK ( IsListed(sReason) );
		CHECK_FALSE ( IsListed(sSecondReason) );
#endif

		Awake = std::move(Second);
		CHECK ( Awake.IsActive() );
		CHECK_FALSE ( Second.IsActive() );

		Awake.Release();
		CHECK_FALSE ( Awake.IsActive() );
#ifdef DEKAF2_IS_MACOS
		CHECK_FALSE ( IsListed(sReason) );
#endif
	}

	SECTION("the display")
	{
		auto sReason = kFormat("dekaf2 utests {} display", kGetPid());

		KKeepAwake Awake(sReason, KKeepAwake::Keep::Display);

#ifdef DEKAF2_IS_LINUX
		// logind has no lock for the display
		CHECK_FALSE ( Awake.IsActive() );
		CHECK ( Awake.GetLastErrorCode() == KKeepAwake::NotSupported );
		CHECK_FALSE ( Awake.GetLastError().empty() );
#else
		INFO  ( Awake.GetLastError() );
		CHECK ( Awake.IsActive() );
		CHECK_FALSE ( Awake.HasError() );
#endif
#ifdef DEKAF2_IS_MACOS
		CHECK ( IsListed(sReason) );
#endif
	}
}
