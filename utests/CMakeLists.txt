cmake_minimum_required(VERSION 3.13)

project(dekaf2-utests)

if (CMAKE_VERSION VERSION_GREATER_EQUAL 3.20)
	set(CMAKE_CXX_STANDARD 23)
else()
	set(CMAKE_CXX_STANDARD 20)
endif()
#set(CMAKE_CXX_STANDARD_REQUIRED ON)

# older cmake versions do not support the test for IS_TOP_LEVEL
if (CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
	set(dekaf2-utests_IS_TOP_LEVEL ON)
else()
	set(dekaf2-utests_IS_TOP_LEVEL OFF)
endif()

if (dekaf2-utests_IS_TOP_LEVEL OR NOT DEKAF2_GENERATED_FILES_DIR)
	set(DEKAF2_INHERIT_BUILD_FLAGS ON)
	find_package(dekaf2 2.0 REQUIRED)
	set(DEKAF2_NAMESPACE "dekaf2::")
else()
	set(DEKAF2_NAMESPACE)
endif()

set (UHEADERS
	catch.hpp
)

# keep alphabetic sort order
set (USOURCES
	main.cpp
	kctype_tests.cpp
	kallocator_tests.cpp
	karenaallocator_tests.cpp
	kassociative_tests.cpp
	kacmeclient_tests.cpp
	kacmemanager_tests.cpp
	kargon2_tests.cpp
	kawsauth_tests.cpp
	kbackoff_tests.cpp
	kbase64_tests.cpp
	kbcrypt_tests.cpp
	kbit_tests.cpp
	kbitfields_tests.cpp
	kblockcipher_tests.cpp
	kcache_tests.cpp
	kcaseless_tests.cpp
	kcasestring_tests.cpp
	kcbor_tests.cpp
	kchildprocess_tests.cpp
	kcompatibility_tests.cpp
	kcompression_tests.cpp
	kcompressioncache_tests.cpp
	kconfig_tests.cpp
	kcookie_tests.cpp
	kcountingstreambuf_tests.cpp
	kcrc_tests.cpp
	kcsr_tests.cpp
	kcsv_tests.cpp
	kdate_tests.cpp
	kdatedlogfile_tests.cpp
	kdiff_tests.cpp
	kduration_tests.cpp
	kencode_tests.cpp
	keraseremove_tests.cpp
	kexception_tests.cpp
	kfilesystem_tests.cpp
	kfilewatch_tests.cpp
	kfindsetofchars_tests.cpp
	kformat_tests.cpp
	kformtable_tests.cpp
	kgeoip_tests.cpp
	kgetruntimestack_tests.cpp
	khash_tests.cpp
	khmac_tests.cpp
	khtmlparser_tests.cpp
	khtmlcontentblocks_tests.cpp
	khtmldom_cursor_tests.cpp
	khtmldom_node_tests.cpp
	khtmldom_tests.cpp
	khtmlentities_tests.cpp
	kchunkedtransfer_tests.cpp
	kcircuitbreaker_tests.cpp
	khttp_header_tests.cpp
	khttp_method_tests.cpp
	khttp_request_tests.cpp
	khttp_response_tests.cpp
	khttpclient_tests.cpp
	khttp2_tests.cpp
	khttp3_tests.cpp
	khttpcompression_tests.cpp
	khttplog_tests.cpp
	khttpserver_tests.cpp
	kimmediateinputfilter_tests.cpp
	kinpipe_tests.cpp
	kinshell_tests.cpp
	kiostreamsocket_tests.cpp
	kipaddress_tests.cpp
	kipnetwork_tests.cpp
	kjoin_tests.cpp
	kjson_tests.cpp
	kjson2_tests.cpp
	kjsonsample_tests.cpp
	kjsonschema_tests.cpp
	kjuliandate_tests.cpp
	klockmap_tests.cpp
	klog_tests.cpp
	klogrotate_tests.cpp
	kmailspool_tests.cpp
	kpoll_tests.cpp
	ksmtp_tests.cpp
	kmemorymap_tests.cpp
	kmessagedigest_tests.cpp
	kmessageformat_tests.cpp
	kmetrics_tests.cpp
	kmetricscollectors_tests.cpp
	kmime_tests.cpp
	kmodifyingstreambuf_tests.cpp
	kmpsearch_tests.cpp
	kmqtt_tests.cpp
	kmru_tests.cpp
	kndjson_tests.cpp
	knetworkinterface_tests.cpp
	kngram_tests.cpp
	koptions_tests.cpp
	koutpipe_tests.cpp
	koutputtemplate_tests.cpp
	koutshell_tests.cpp
	kparallel_tests.cpp
	kpasswordhash_tests.cpp
	kpersist_tests.cpp
	kpipe_tests.cpp
	kpluralrules_tests.cpp
	kpty_tests.cpp
	kpool_tests.cpp
	kprops_tests.cpp
	kqrcode_tests.cpp
	kquotedprintable_tests.cpp
	krandom_tests.cpp
	kreader_tests.cpp
	kredact_tests.cpp
	kreedsolomon_tests.cpp
	kregex_tests.cpp
	kreplacer_tests.cpp
	krest_tests.cpp
	krestclient_tests.cpp
	krestmetrics_tests.cpp
	krestserver_tests.cpp
	kratelimiter_tests.cpp
	kconnectionlimiter_tests.cpp
	kron_tests.cpp
	kschedule_tests.cpp
	kscheduledtask_tests.cpp
	kkeepawake_tests.cpp
	krow_tests.cpp
	krsa_tests.cpp
	krsacert_tests.cpp
	krsakey_tests.cpp
	krsasign_tests.cpp
	kserversentevent_tests.cpp
	kserversenteventserver_tests.cpp
	kservice_utils_tests.cpp
	ksharedmemory_tests.cpp
	ksecretstore_tests.cpp
	ksession_tests.cpp
	ksessioncachingstore_tests.cpp
	ksharedptr_tests.cpp
	ksharedref_tests.cpp
	ksignals_tests.cpp
	ksnippets_tests.cpp
	ksourcelocation_tests.cpp
	ksplit_tests.cpp
	ksql_tests.cpp
	ksqlite_tests.cpp
	kstack_tests.cpp
	kstreamoptions_tests.cpp
	kstring_tests.cpp
	kstringcatalog_tests.cpp
	kstreambuf_tests.cpp
	kstreambufadaptor_tests.cpp
	kstringstream_tests.cpp
	kstringutils_tests.cpp
	kstringview_tests.cpp
	kstringviewz_tests.cpp
	ksubscribe_tests.cpp
	ksystem_tests.cpp
	ksystemstats_tests.cpp
	ktcpserver_tests.cpp
	kudp_tests.cpp
	ktemperature_tests.cpp
	kthreadpool_tests.cpp
	kthreads_tests.cpp
	kthreadsafe_tests.cpp
	ktime_tests.cpp
	ktimer_tests.cpp
	ktimeseries_tests.cpp
	ktlscontext_tests.cpp
	ktotp_tests.cpp
	ktracecontext_tests.cpp
	kdigestauth_tests.cpp
	ktunnel_tests.cpp
	kuntar_tests.cpp
	kurl_tests.cpp
	kuseragent_tests.cpp
	kutf_tests.cpp
	kutf_iterator_tests.cpp
	kuuid_tests.cpp
	kvariant_tests.cpp
	kversion_tests.cpp
	kwebclient_tests.cpp
	kwebapp_tests.cpp
	kwebauthn_tests.cpp
	kwebobjects_tests.cpp
	kwebui_tests.cpp
	keckey_tests.cpp
	kx25519_tests.cpp
	ked25519sign_tests.cpp
	kopenid_tests.cpp
	kopenidclient_tests.cpp
	kopenidserver_tests.cpp
	khkdf_tests.cpp
	khybridkem_tests.cpp
	kmlkem_tests.cpp
	kwebdav_tests.cpp
	kwebpush_tests.cpp
	kwebserverpermissions_tests.cpp
	kwebsocket_tests.cpp
	kwebsocketserver_stress_tests.cpp
	kwords_tests.cpp
	kwriter_tests.cpp
	kxml_tests.cpp
	kxterm_tests.cpp
	kzip_tests.cpp
	embedded_files_tests.cpp
	features_tests.cpp
	network_tests.cpp
	simd_tests.cpp
	string_balance_tests.cpp
)

add_executable(dekaf2-utests EXCLUDE_FROM_ALL ${UHEADERS} ${USOURCES})

# the string catalogs in strings/ as a generated header, for kstringcatalog_tests.cpp -
# which also compares the embedded bytes with the files
dekaf2_embed_strings(dekaf2-utests strings NAMESPACE utest_strings)
# the same files through dekaf2_embed_files(), all of them and those of one pattern,
# for embedded_files_tests.cpp
dekaf2_embed_files(dekaf2-utests strings NAMESPACE utest_files)
dekaf2_embed_files(dekaf2-utests strings NAMESPACE utest_files_de GLOB "de-*.json")
target_compile_definitions(dekaf2-utests PRIVATE DEKAF2_UTEST_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")

if (DEKAF2_HAS_SQLITE3)
	target_link_libraries(dekaf2-utests ${DEKAF2_NAMESPACE}dekaf2${DEKAF2_LINK_SHARED} ${DEKAF2_NAMESPACE}ksqlite${DEKAF2_LINK_SHARED} ${DEKAF2_NAMESPACE}ksql2${DEKAF2_LINK_SHARED} ${DEKAF2_NAMESPACE}re2)
else()
	target_link_libraries(dekaf2-utests ${DEKAF2_NAMESPACE}dekaf2${DEKAF2_LINK_SHARED} ${DEKAF2_NAMESPACE}ksql2${DEKAF2_LINK_SHARED} ${DEKAF2_NAMESPACE}re2)
endif()

# kcompression_tests.cpp compares with the gzip filter of boost::iostreams: with a
# static boost_iostreams that needs zlib in this link, and a shared libdekaf2 does
# not pass its private libraries on
find_package(ZLIB QUIET)
if (ZLIB_FOUND)
	target_link_libraries(dekaf2-utests ZLIB::ZLIB)
endif()

find_package(GoogleBench QUIET)
if (GoogleBench_FOUND)
	add_executable(dekaf2-benchmark EXCLUDE_FROM_ALL benchmarks.cpp)
	target_link_libraries(dekaf2-benchmark ${DEKAF2_NAMESPACE}dekaf2${DEKAF2_LINK_SHARED} ${GOOGLEBENCH_LIBRARIES})
	target_include_directories(dekaf2-benchmark PRIVATE ${GOOGLEBENCH_INCLUDE_DIRS})
endif()
