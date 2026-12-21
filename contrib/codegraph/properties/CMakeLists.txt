cmake_minimum_required(VERSION 3.24)
project(codegraph-properties LANGUAGES C CXX)

# Property tests of the CodeGraph role's pure code: the files that include no Flow header. This is a project of its own,
# so that changing a test does not rebuild fdbserver. Run it with run.sh, which `nix develop .#lean` supplies with
# WITNESS_DIR (github.com/V-Sekai-fire/contract-witness-cpp) and doctest.

find_package(doctest REQUIRED)
if(NOT EXISTS "$ENV{WITNESS_DIR}/include/witness/ladder.h")
  message(FATAL_ERROR "WITNESS_DIR does not hold contract-witness-cpp")
endif()

get_filename_component(ROLE "${CMAKE_CURRENT_SOURCE_DIR}/../../../fdbserver/codegraph" ABSOLUTE)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_C_STANDARD 11)
add_compile_options(-O2 -g -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all)
add_link_options(-fsanitize=address,undefined)
enable_testing()

include_directories($ENV{WITNESS_DIR}/include ${ROLE}/include ${ROLE}/include/fdbserver/codegraph)

# The real code: every property holds.
# Sources after the first are linked as they are.
function(property_test test source)
  # Compiled once, and linked with the real code and with each planted copy.
  add_library(${test}_object OBJECT ${test}.cpp)
  target_link_libraries(${test}_object PUBLIC doctest::doctest)
  foreach(extra ${ARGN})
    target_sources(${test}_object PRIVATE ${ROLE}/${extra})
  endforeach()
  add_executable(${test} ${ROLE}/${source})
  target_link_libraries(${test} PRIVATE ${test}_object)
  set_target_properties(${test} PROPERTIES LINKER_LANGUAGE CXX)
  add_test(NAME ${test} COMMAND ${test})
endfunction()

# A copy of the code with `from` replaced by `to`: `property` must be falsified on all eight shapes. Matching its report
# rather than the exit code means that a crash, or another property failing, does not count.
function(planted_test name test source property from to)
  file(READ ${ROLE}/${source} text)
  string(REPLACE "${from}" "${to}" planted "${text}")
  if(planted STREQUAL text)
    message(FATAL_ERROR "planted build ${name}: '${from}' is not in ${source}")
  endif()
  get_filename_component(extension ${source} EXT)
  set(copy ${CMAKE_CURRENT_BINARY_DIR}/planted/${name}${extension})
  file(CONFIGURE OUTPUT ${copy} CONTENT "${planted}" @ONLY)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${ROLE}/${source})
  add_executable(planted_${name} ${copy})
  target_link_libraries(planted_${name} PRIVATE ${test}_object)
  set_target_properties(planted_${name} PROPERTIES LINKER_LANGUAGE CXX)
  add_test(NAME planted_${name} COMMAND planted_${name})
  set_tests_properties(planted_${name} PROPERTIES
    PASS_REGULAR_EXPRESSION "${property}: falsified on 8/8 shapes"
    # The planted builds must be found on a known seed, whatever seed the real code gets.
    ENVIRONMENT "PROPERTY_SEED=20261221;ONLY=${property}")
endfunction()

property_test(test_writer_claim writer_claim_gen.c)
planted_test(claim_last_word_ordered test_writer_claim writer_claim_gen.c "holds exactly for the stored claim"
  "(o3 == p3)" "(o3 >= p3)")
planted_test(claim_high_epoch_ordered test_writer_claim writer_claim_gen.c "holds exactly for the stored claim"
  "(eh == sh)" "(eh <= sh)")
planted_test(epoch_carry_missed test_writer_claim writer_claim_gen.c "the next epoch is one more"
  "return (high + 1u)" "return (high + 0u)")
planted_test(epoch_carry_early test_writer_claim writer_claim_gen.c "the next epoch is one more"
  "4294967295u)" "4294967294u)")

property_test(test_scale scale_gen.c)
planted_test(scale_grows_at_threshold test_scale scale_gen.c "matches the written rule"
  "if ((current * high) < load)" "if (!(load < (current * high)))")
planted_test(scale_shrinks_on_current test_scale scale_gen.c "a constant load settles"
  "((current - 1u) * low)" "((current + 1u) * (high + low))")
planted_test(scale_past_limit test_scale scale_gen.c "stays in range"
  "{ return most; } else { if (current == 0u)" "{ return (most + 1u); } else { if (current == 0u)")
planted_test(scale_adds_one test_scale scale_gen.c "matches the written rule"
  "return (current + current)" "return (current + 1u)")

property_test(test_place place_gen.c)
planted_test(place_wrong_shift test_place place_gen.c "matches the written rule" "(h >> 13u)" "(h >> 12u)")
planted_test(place_skips_last test_place place_gen.c "matches the written rule"
  "while (i < count)" "while ((i + 1u) < count)")
planted_test(place_order_matters test_place place_gen.c "order does not matter"
  "(best_h < h)" "((best_h >> 28u) < (h >> 28u))")
planted_test(place_unlisted test_place place_gen.c "the worker is listed" "return best;" "return (best ^ 2u);")
planted_test(place_moves_on_loss test_place place_gen.c "losing another worker moves nothing"
  "h = (shard ^ (w * 2654435761u))" "h = ((shard + count) ^ (w * 2654435761u))")

property_test(test_pool Pool.cpp scale_gen.c)
planted_test(pool_keeps_dead test_pool Pool.cpp "a dead worker leaves the list"
  "> rules.deadSeconds" "> 5 * rules.deadSeconds")
planted_test(pool_no_grace test_pool Pool.cpp "a new manager waits before it recruits"
  "now - started < rules.graceSeconds" "now - started < 0 * rules.graceSeconds")
planted_test(pool_no_drain test_pool Pool.cpp "a leaving worker drains first"
  "return !member.leaving || now - *member.leaving < rules.drainSeconds;" "return !member.leaving;")
planted_test(pool_stops_listed test_pool Pool.cpp "a listed worker is not told to stop"
  "return !member.leaving || now - *member.leaving < rules.drainSeconds;" "return !member.leaving && load < 100000 / 4096;")
planted_test(pool_lists_twice test_pool Pool.cpp "never more than the most"
  "return missing;" "return missing + (missing > 0 ? rules.most : 0);")
planted_test(pool_never_replaces test_pool Pool.cpp "never fewer than the least for long"
  "return missing;" "return now < 10 ? missing : 0;")
planted_test(pool_shares_slot test_pool Pool.cpp "a slot belongs to one worker"
  "if (member.id != id)" "if (member.id != id && load > 1000)")
planted_test(pool_flaps test_pool Pool.cpp "a constant load settles"
  "rules.high, rules.low, rules.least" "rules.high, 3 * rules.high, rules.least")
planted_test(pool_forgets test_pool Pool.cpp "a new manager keeps the running workers"
  "if (slot == 0)" "if (slot == 0 || (slot % 2 == 0 && now > 9 && !members.contains(slot)))")

property_test(test_http Http.cpp)
planted_test(http_token_prefix test_http Http.cpp "the refusal follows the rule"
  "given.size() != expected.size() || expected.empty()" "given.size() < expected.size() || expected.empty()")
planted_test(http_last_byte_free test_http Http.cpp "the refusal follows the rule"
  "i < expected.size(); i++" "i + 1 < expected.size(); i++")
planted_test(http_length_before_token test_http Http.cpp "without the token the answer is always 401"
  "	if (!sameToken(request.token, expectedToken)) {" "	if (request.bodyBytes == 2) {\n\t\treturn 0;\n\t}\n	if (!sameToken(request.token, expectedToken)) {")
planted_test(http_any_scheme test_http Http.cpp "the refusal follows the rule"
  "if (sameWord(value.substr(0, SCHEME.size()), SCHEME))" "if (value.size() > SCHEME.size())")
planted_test(http_body_one_over test_http Http.cpp "the refusal follows the rule"
  "value_or(0) > mostBodyBytes" "value_or(0) > mostBodyBytes + 1")
planted_test(http_head_off_by_two test_http Http.cpp "a good head is read as sent"
  "head.bytes = end + 4" "head.bytes = end + 2")
planted_test(http_answers_early test_http Http.cpp "a head cut short waits for more"
  "received.size() >= HTTP_HEAD_BYTES ? 431 : 0" "received.size() >= 1 ? 431 : 0")
planted_test(http_takes_malformed test_http Http.cpp "a malformed head is refused"
  "head.status = received.size() >= HTTP_HEAD_BYTES ? 431 : 0;" "head.status = 0;" "	if (head.status != 200) {" "	if (head.status == 0) {")
