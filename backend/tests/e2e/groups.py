"""The groups the tests run in at GitHub, each on servers and a database of its own, so that several jobs share the time. A test builds on the ones that come before it in the
plan, and a group has all of those its tests need. The run says so when a test of the plan is in none of them: without a group nothing would ever play it there."""

# In every group: accounts that others sign in with, and the look at the log of changes that all of the group was written into
ALWAYS = ("test_setup", "test_accounts", "test_mails", "test_codes", "test_log_of_the_run")

GROUPS = {
    "money": """
        test_billing test_billing_fixes test_overage_escapes test_balance test_solo_balance test_content test_game_mail_accounts test_game_mail_sending test_game_mail_logins
        test_game_mail_reset test_game_mail_addresses test_game_mail_templates test_game_mail_languages test_game_mail_code_looks test_game_mail_pictures
        test_game_mail_choices test_game_mail_sdks test_game_mail_takeover test_game_mail_unlimited test_game_mail_lanes test_game_mail_stop test_game_mail_removed
        test_game_mail_names test_content_module test_content_storage test_plugin_settings test_code_rests test_kumi test_site test_hero test_docs test_docs_mcp
        test_pre_registration test_came_from test_jams test_jam_places test_jam_sign_up test_jam_gifts test_status test_numbers test_plan_ends test_revenue test_gifted_balance
        test_balance_after_subscription test_payment_attacks test_trials test_prices test_payment_orders test_payments_switched test_paddle_hangs test_payments_of_many
        test_payment_links test_payments_on_servers test_use_of_members test_use_of_two_rows test_use_counted_twice test_plan_store test_plan_page test_plan_prices
        test_plan_checkouts test_plan_import test_plans test_metrics
    """.split(),
    "network": """
        test_site test_use_that_waits_with_scylla test_new_name test_back_to_before test_network test_main_moves test_new_games test_member_addresses test_scylla_login
        test_releases test_copies test_rollouts test_game_mail_nodes test_costs_nodes test_use_over_main test_use_that_waited test_main_out_of_a_copy test_first_day
        test_made_up_use test_jam_nodes test_plans_nodes test_plans_older_node test_alerts test_database_alert test_telegram test_watchdog test_operations test_secrets_locked
        test_second_factor
    """.split(),
    "players": """
        test_access_ends test_sql_injection test_google test_order test_profile test_games test_game_limit_race test_modules test_players test_tls test_links
        test_link_new_address test_limits test_cors test_tokens test_player_list test_guests test_player_goes_while_it_writes test_google_players test_guest_cleanup
        test_player_actions test_sdk_access test_native_siv test_native_sdk test_native_rooms test_native_sync test_native_links test_native_faults test_native_tls
        test_native_files test_native_timeline test_godot test_unity test_player_data test_realtime test_realtime_and_data test_usage test_costs test_ready_mail_trouble
        test_ready_mail_stops test_ready_mail_nodes
    """.split(),
    "office": """
        test_log_steps test_undo test_undo_shown test_undo_harm test_slow_log test_log_server test_files_in_copies test_two_of_one_server test_office_papers
        test_office_restore test_office_late_events test_office_own_name test_office_cut_off test_office_alone test_office_late_server test_office_node
        test_office_signed_out test_office_slow_node
    """.split(),
    "worlds": """
        test_site test_worlds test_room_worlds test_sync test_world_objects test_interest test_sync_cheats test_sync_places test_sync_beside test_sync_calls test_web_sync
        test_account_steps test_email_move_ends_sessions test_hash_fairness test_local_needs_secret test_protocol_limits test_site_limits test_account_limits
        test_player_guesses test_code_race test_reset_spam test_known_device test_foreign_origin test_slow_clients test_slow_body test_unread_answers test_slow_readers
        test_slow_downloads test_quiet_sockets test_database_outage test_slow_statement test_ended_connections test_refused_upload test_scylla_outage test_silent_player
        test_main_restart_keeps_regions test_start_waits_for_database test_migrations_wait test_file_limit test_remote_shutdown test_remote_crash test_remote_hang
        test_remote_move test_home_away test_node_comes_back test_remote_gift test_remote_open test_remote_flood test_blocked_call test_older_node test_disk_full
        test_main_crash
    """.split(),
    "rooms": """
        test_plugins test_deploy_keys test_oauth test_oauth_ends test_mcp test_cli test_loops test_physics test_hostile_arguments test_lost_transaction test_rooms
        test_room_fairness test_limit_races test_join_at_once test_lost_messages test_webtransport test_fps_example test_cubes_example test_exclusive_connections test_storage
        test_file_tunnels test_file_check test_cache test_ready_mail_check test_ready_mail_names test_ready_mail_testers test_ready_mail_sending test_ready_mail_proof
        test_ready_mail_moves test_ready_mail_limits test_native_reconnect test_broken_member test_member_trips test_member_quic test_far_clock test_forgotten_member
        test_older_member test_silent_region test_failing_writes test_calls_beside test_writes_in_parts test_busy_row test_silent_server test_close_and_write test_many_starts
        test_lost_answers test_slow_games test_slow_worlds test_home_starts_again test_join_while_it_starts test_home_takes_less test_admin_unlock test_admin_confirm
        test_admin_guesses test_admin_lost_things test_admin_table test_plan_gate test_every_mail
    """.split(),
}

# What each job plays, in about the same time. The workflow names its parts like 1/3
PARTS = (("network", "players"), ("money", "office"), ("worlds", "rooms"))


def missing(plan, named):
    """What is wrong with the groups for the names of a plan, empty when every test that runs without being asked for has a place."""
    known = set(ALWAYS).union(*GROUPS.values())
    nowhere = [name for name in plan if name not in known and name not in named]
    gone = sorted(known - set(plan))
    alone = sorted(set(GROUPS) - {name for part in PARTS for name in part})

    return "; ".join(words for words in (
        f"in no group: {', '.join(nowhere)}, add them to tests/e2e/groups.py beside the tests they build on" if nowhere else "",
        f"in a group and not in the plan: {', '.join(gone)}" if gone else "",
        f"groups no job plays: {', '.join(alone)}" if alone else "") if words)


def of_part(part):
    """The groups of a part like 2/3. The workflow and this file have to agree on how many there are, or some would never run."""
    number, _, all_of_them = part.partition("/")

    if all_of_them != str(len(PARTS)) or number not in map(str, range(1, len(PARTS) + 1)):
        raise ValueError(f"there are {len(PARTS)} parts, 1/{len(PARTS)} is the first one")

    return PARTS[int(number) - 1]
