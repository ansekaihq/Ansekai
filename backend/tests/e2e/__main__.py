#!/usr/bin/env python3
"""Runs the real server against a test database, a fake Google and a fake mail server.

Usage: python3 tests/e2e path/to/ansekai [suite or test ...]

Without names every test runs in order, except the fuzzer and the soak that run only when named: tests/e2e build/ansekai fuzz or soak. A name is a suite like rooms or a test like test_webtransport (or webtransport),
the tests it needs run before it. E2E_ONLY=test_x picks one like a name does. group:money plays one of the groups of groups.py, which work on their own, and
--part 2/3 only prints the groups of one of the jobs at GitHub.

Usage of a network can live in ScyllaDB, the tests use the container of a developer. E2E_NO_SCYLLA=1 runs those that don't need one:
    docker run -d --name ansekai-scylla-dev -p 127.0.0.1:9142:9042 scylladb/scylla:2025.1 --smp 1 --memory 1G --overprovisioned 1 --developer-mode 1

The native SDK runs when SDKs/native/build/ansekai_smoke is built. WebTransport needs aioquic and is skipped without it, a real browser runs too with ANSEKAI_E2E_CHROMIUM and playwright-core in NODE_PATH.
"""
import http.server
import os
import socketserver
import subprocess
import sys
import tempfile
import threading
import time

import accounts
import admin_gate
import oauth
import security
import alerts
import amazon
import operations
import metrics
import billing
import connections
import content
import faults
import fuzz
import game_mail
import games
import groups
import jams
import kumi
import latency
import load
import members
import native
import network
import new_games
import office
import office_log
import plans
import players
import ready_mail
import realtime
import rooms
import server_code
import shares
import soak
import storage
import sync
import worlds
import stress
import usage
import way_back
import website
from faultproxy import FaultProxy
from harness import (ADMIN, CLIENT_ID, DATABASE, DATABASE_PROXY_PORT, FRONTEND_SECRET, GOOGLE_PORT, GOSSIP_PORT, MAIN_NAME, PEER_PORT, PORT, PUBLIC, SCYLLA_KEYSPACE, SCYLLA_PORT, SCYLLA_PROXY_PORT, SECRET_KEY, SETUP_TOKEN, SMTP_PORT, TCP_PORT,
                     TLS_PORT, UDP_PORT, WITH_SCYLLA, FakeGoogle, FakeSmtp, cql, proxies, running, server_environment, server_process, stop_nodes, wait_for_server, check, sql)


class Step:
    """A test of the run: what it gives to the ones after it and what it needs from the ones before it."""

    def __init__(self, suite, test, gives=None, needs=None, named=False):
        self.suite = suite.__name__
        self.test = test
        self.name = test.__name__
        self.gives = gives
        self.needs = needs
        self.named = named  # Only when asked for by name, like the fuzzer that takes minutes


# The order of a whole run, the network goes last because its setup changes what every request sees
PLAN = [
    Step(website, website.test_setup, gives="admin"),
    Step(accounts, accounts.test_accounts),
    Step(accounts, accounts.test_mails),
    Step(accounts, accounts.test_codes),
    Step(accounts, accounts.test_access_ends),
    Step(accounts, accounts.test_sql_injection),
    Step(accounts, accounts.test_google),
    Step(accounts, accounts.test_order),
    Step(accounts, accounts.test_profile),
    Step(games, games.test_games),
    Step(games, games.test_game_limit_race),
    Step(games, games.test_modules, gives="module game"),
    Step(games, games.test_players, needs="module game"),
    Step(connections, connections.test_tls),
    Step(connections, connections.test_links),
    Step(connections, connections.test_link_new_address),
    Step(connections, connections.test_limits),
    Step(accounts, accounts.test_cors),
    Step(players, players.test_tokens),
    Step(players, players.test_player_list),
    Step(players, players.test_guests),
    Step(players, players.test_player_goes_while_it_writes),
    Step(players, players.test_google_players),
    Step(players, players.test_guest_cleanup),
    Step(players, players.test_player_actions),
    Step(games, games.test_sdk_access),
    Step(native, native.test_native_siv),
    Step(native, native.test_native_sdk),
    Step(native, native.test_native_rooms),
    Step(native, native.test_native_sync),
    Step(native, native.test_native_links),
    Step(native, native.test_native_faults),
    Step(native, native.test_native_tls),
    Step(native, native.test_native_files),
    Step(native, native.test_native_timeline),
    Step(native, native.test_godot),
    Step(native, native.test_unity),
    Step(players, players.test_player_data),
    Step(realtime, realtime.test_realtime),
    Step(realtime, realtime.test_realtime_and_data),
    Step(usage, usage.test_usage),
    Step(usage, usage.test_costs),
    Step(billing, billing.test_billing),
    Step(billing, billing.test_billing_fixes),
    Step(billing, billing.test_overage_escapes),
    Step(billing, billing.test_balance),
    Step(billing, billing.test_solo_balance),
    Step(server_code, server_code.test_plugins),
    Step(server_code, server_code.test_deploy_keys),
    Step(oauth, oauth.test_oauth),
    Step(oauth, oauth.test_oauth_ends),
    Step(oauth, oauth.test_mcp),
    Step(server_code, server_code.test_cli),
    Step(server_code, server_code.test_loops),
    Step(server_code, server_code.test_physics),
    Step(server_code, server_code.test_hostile_arguments),
    Step(server_code, server_code.test_lost_transaction),
    Step(rooms, rooms.test_rooms),
    Step(rooms, rooms.test_room_fairness),
    Step(rooms, rooms.test_limit_races),
    Step(rooms, rooms.test_join_at_once),
    Step(rooms, rooms.test_lost_messages),
    Step(rooms, rooms.test_webtransport),
    Step(rooms, rooms.test_fps_example),
    Step(rooms, rooms.test_cubes_example),
    Step(connections, connections.test_exclusive_connections),
    Step(storage, storage.test_storage),
    Step(storage, storage.test_file_tunnels),
    Step(storage, storage.test_file_check),
    Step(storage, storage.test_cache),
    Step(content, content.test_content),
    Step(game_mail, game_mail.test_game_mail_accounts),
    Step(game_mail, game_mail.test_game_mail_sending),
    Step(game_mail, game_mail.test_game_mail_logins),
    Step(game_mail, game_mail.test_game_mail_reset),
    Step(game_mail, game_mail.test_game_mail_addresses),
    Step(game_mail, game_mail.test_game_mail_templates),
    Step(game_mail, game_mail.test_game_mail_languages),
    Step(game_mail, game_mail.test_game_mail_code_looks),
    Step(game_mail, game_mail.test_game_mail_pictures),
    Step(game_mail, game_mail.test_game_mail_choices),
    Step(game_mail, game_mail.test_game_mail_sdks),
    Step(game_mail, game_mail.test_game_mail_takeover),
    Step(game_mail, game_mail.test_game_mail_unlimited, needs="admin"),
    Step(game_mail, game_mail.test_game_mail_lanes),
    Step(game_mail, game_mail.test_game_mail_stop),
    Step(game_mail, game_mail.test_game_mail_removed),
    Step(game_mail, game_mail.test_game_mail_names),
    Step(ready_mail, ready_mail.test_ready_mail_check, needs="admin"),
    Step(ready_mail, ready_mail.test_ready_mail_names, needs="admin"),
    Step(ready_mail, ready_mail.test_ready_mail_testers, needs="admin"),
    Step(ready_mail, ready_mail.test_ready_mail_sending, needs="admin"),
    Step(ready_mail, ready_mail.test_ready_mail_proof, needs="admin"),
    Step(ready_mail, ready_mail.test_ready_mail_moves, needs="admin"),
    Step(ready_mail, ready_mail.test_ready_mail_limits, needs="admin"),
    Step(ready_mail, ready_mail.test_ready_mail_trouble, needs="admin"),
    Step(ready_mail, ready_mail.test_ready_mail_stops, needs="admin"),
    Step(content, content.test_content_module),
    Step(content, content.test_content_storage),
    Step(server_code, server_code.test_plugin_settings),
    Step(server_code, server_code.test_code_rests, needs="admin"),
    Step(kumi, kumi.test_kumi),
    Step(website, website.test_site, needs="admin"),
    Step(website, website.test_hero, needs="admin"),
    Step(website, website.test_docs, needs="admin"),
    Step(oauth, oauth.test_docs_mcp, needs="admin"),
    Step(website, website.test_pre_registration, needs="admin"),
    Step(office_log, office_log.test_came_from, needs="admin"),
    Step(jams, jams.test_jams, needs="admin"),
    Step(jams, jams.test_jam_places, needs="admin"),
    Step(jams, jams.test_jam_sign_up, needs="admin"),
    Step(jams, jams.test_jam_gifts, needs="admin"),  # After it the revenue is looked at, which has nothing of the balance given here
    Step(website, website.test_status, needs="admin"),
    Step(website, website.test_numbers, needs="admin"),
    Step(billing, billing.test_plan_ends, needs="admin"),
    Step(billing, billing.test_revenue, needs="admin"),
    Step(billing, billing.test_gifted_balance, needs="admin"),
    Step(billing, billing.test_balance_after_subscription, needs="admin"),
    Step(billing, billing.test_payment_attacks, needs="admin"),
    Step(billing, billing.test_trials, needs="admin"),
    Step(billing, billing.test_prices, needs="admin"),
    Step(billing, billing.test_payment_orders, needs="admin"),
    Step(billing, billing.test_payments_switched, needs="admin"),
    Step(billing, billing.test_paddle_hangs, needs="admin"),
    Step(billing, billing.test_payments_of_many, needs="admin"),
    Step(billing, billing.test_payment_links, needs="admin"),
    Step(billing, billing.test_payments_on_servers, needs="admin"),
    Step(billing, billing.test_use_of_members, needs="admin"),
    Step(billing, billing.test_use_of_two_rows, needs="admin"),
    Step(billing, billing.test_use_that_waits_with_scylla, needs="admin"),
    Step(billing, billing.test_use_counted_twice, needs="admin"),
    Step(shares, shares.test_new_name, needs="admin"),  # The main is alone in its network until the tests below
    Step(shares, shares.test_back_to_before, needs="admin"),
    Step(office_log, office_log.test_log_steps),
    Step(office_log, office_log.test_undo, needs="admin"),
    Step(office_log, office_log.test_undo_shown, needs="admin"),
    Step(office_log, office_log.test_undo_harm, needs="admin"),
    Step(office_log, office_log.test_slow_log, needs="admin"),
    Step(office_log, office_log.test_log_server, needs="admin"),
    Step(plans, plans.test_plan_store, needs="admin"),
    Step(plans, plans.test_plan_page, needs="admin"),
    Step(plans, plans.test_plan_prices, needs="admin"),
    Step(plans, plans.test_plan_checkouts, needs="admin"),
    Step(plans, plans.test_plan_import, needs="admin"),
    Step(plans, plans.test_plans, needs="admin"),
    Step(metrics, metrics.test_metrics, needs="admin"),  # Before the network tests leave members that new games could go to
    Step(native, native.test_native_reconnect, needs="admin"),
    Step(network, network.test_network, needs="admin"),
    Step(network, network.test_main_moves),
    Step(members, members.test_broken_member, needs="admin"),
    Step(members, members.test_member_trips, needs="admin"),
    Step(new_games, new_games.test_new_games, needs="admin"),
    Step(members, members.test_member_quic, needs="admin"),
    Step(members, members.test_far_clock, needs="admin"),
    Step(members, members.test_forgotten_member, needs="admin"),
    Step(members, members.test_member_addresses, needs="admin"),
    Step(members, members.test_older_member, needs="admin"),
    Step(members, members.test_silent_region, needs="admin"),
    Step(members, members.test_failing_writes, needs="admin"),
    Step(members, members.test_calls_beside, needs="admin"),
    Step(members, members.test_writes_in_parts, needs="admin"),
    Step(members, members.test_busy_row, needs="admin"),
    Step(members, members.test_silent_server, needs="admin"),
    Step(members, members.test_close_and_write, needs="admin"),
    Step(members, members.test_many_starts, needs="admin"),
    Step(members, members.test_lost_answers, needs="admin"),
    Step(members, members.test_slow_games, needs="admin"),
    Step(members, members.test_slow_worlds, needs="admin"),
    Step(members, members.test_home_starts_again, needs="admin"),
    Step(members, members.test_join_while_it_starts, needs="admin"),
    Step(members, members.test_home_takes_less, needs="admin"),
    Step(network, network.test_scylla_login, needs="admin"),
    Step(network, network.test_releases, needs="admin"),
    Step(network, network.test_copies, needs="admin"),
    Step(way_back, way_back.test_files_in_copies, needs="admin"),
    Step(network, network.test_rollouts, needs="admin"),
    Step(way_back, way_back.test_two_of_one_server, needs="admin"),
    Step(game_mail, game_mail.test_game_mail_nodes, needs="admin"),
    Step(ready_mail, ready_mail.test_ready_mail_nodes, needs="admin"),
    Step(usage, usage.test_costs_nodes, needs="admin"),
    Step(shares, shares.test_use_over_main, needs="admin"),
    Step(shares, shares.test_use_that_waited, needs="admin"),
    Step(shares, shares.test_main_out_of_a_copy, needs="admin"),
    Step(shares, shares.test_first_day, needs="admin"),
    Step(shares, shares.test_made_up_use, needs="admin"),
    Step(office, office.test_office_papers, needs="admin"),
    Step(office, office.test_office_restore, needs="admin"),
    Step(office, office.test_office_late_events, needs="admin"),
    Step(office, office.test_office_own_name, needs="admin"),
    Step(office, office.test_office_cut_off, needs="admin"),
    Step(office, office.test_office_alone, needs="admin"),
    Step(office, office.test_office_late_server, needs="admin"),
    Step(office, office.test_office_node, needs="admin"),
    Step(office, office.test_office_signed_out, needs="admin"),
    Step(office, office.test_office_slow_node, needs="admin"),
    Step(jams, jams.test_jam_nodes, needs="admin"),
    Step(plans, plans.test_plans_nodes, needs="admin"),
    Step(plans, plans.test_plans_older_node, needs="admin"),
    Step(alerts, alerts.test_alerts, needs="admin"),
    Step(alerts, alerts.test_database_alert, needs="admin"),
    Step(alerts, alerts.test_telegram, needs="admin"),
    Step(alerts, alerts.test_watchdog),
    Step(operations, operations.test_operations, needs="admin"),
    Step(security, security.test_secrets_locked),
    Step(security, security.test_second_factor, needs="admin"),
    Step(admin_gate, admin_gate.test_admin_unlock),
    Step(admin_gate, admin_gate.test_admin_confirm),
    Step(admin_gate, admin_gate.test_admin_guesses),
    Step(admin_gate, admin_gate.test_admin_lost_things),
    Step(admin_gate, admin_gate.test_admin_table),
    Step(plans, plans.test_plan_gate),  # Its admin has the inbox of the ones before it, which begin with none
    Step(admin_gate, admin_gate.test_every_mail),
    Step(worlds, worlds.test_worlds),
    Step(worlds, worlds.test_room_worlds),
    Step(sync, sync.test_sync),
    Step(sync, sync.test_world_objects),
    Step(sync, sync.test_interest),
    Step(sync, sync.test_sync_cheats),
    Step(sync, sync.test_sync_places),
    Step(sync, sync.test_sync_beside),
    Step(sync, sync.test_sync_calls),
    Step(sync, sync.test_web_sync),
    Step(security, security.test_account_steps),
    Step(security, security.test_email_move_ends_sessions),
    Step(security, security.test_hash_fairness, needs="admin"),
    Step(security, security.test_local_needs_secret, needs="admin"),
    Step(security, security.test_protocol_limits, needs="admin"),
    Step(security, security.test_site_limits),
    Step(security, security.test_account_limits),
    Step(security, security.test_player_guesses),
    Step(security, security.test_code_race),
    Step(security, security.test_reset_spam),
    Step(security, security.test_known_device),
    Step(security, security.test_foreign_origin),
    Step(security, security.test_slow_clients),
    Step(security, security.test_slow_body),
    Step(security, security.test_unread_answers),
    Step(security, security.test_slow_readers),
    Step(security, security.test_slow_downloads),
    Step(security, security.test_quiet_sockets),
    Step(faults, faults.test_database_outage, needs="admin"),
    Step(faults, faults.test_slow_statement, needs="admin"),
    Step(faults, faults.test_ended_connections, needs="admin"),
    Step(faults, faults.test_refused_upload, needs="admin"),
    Step(faults, faults.test_scylla_outage, needs="admin"),
    Step(faults, faults.test_silent_player, needs="admin"),
    Step(faults, faults.test_main_restart_keeps_regions, needs="admin"),
    Step(faults, faults.test_start_waits_for_database),
    Step(faults, faults.test_migrations_wait),
    Step(faults, faults.test_file_limit),
    Step(fuzz, fuzz.test_network_fuzz, needs="admin", named=True),
    Step(soak, soak.test_soak, named=True),
    Step(load, load.test_room_load, named=True),
    Step(latency, latency.test_remote_latency, needs="admin", named=True),
    Step(latency, latency.test_remote_shutdown, needs="admin"),
    Step(latency, latency.test_remote_crash, needs="admin"),
    Step(latency, latency.test_remote_hang, needs="admin"),
    Step(latency, latency.test_remote_move, needs="admin"),
    Step(latency, latency.test_home_away, needs="admin"),
    Step(latency, latency.test_node_comes_back, needs="admin"),
    Step(latency, latency.test_remote_gift, needs="admin"),
    Step(latency, latency.test_remote_open, needs="admin"),
    Step(latency, latency.test_remote_flood, needs="admin"),
    Step(latency, latency.test_blocked_call, needs="admin"),
    Step(latency, latency.test_older_node, needs="admin"),
    Step(stress, stress.test_http_stress, named=True),
    Step(faults, faults.test_disk_full, needs="admin"),
    Step(office_log, office_log.test_log_of_the_run),
    Step(faults, faults.test_main_crash, needs="admin"),  # Last, the main of the run is another process after it
]


def pick(names):
    """The steps of the names in the order of the plan, with the steps whose results they need."""
    if not names:
        return [step for step in PLAN if not step.named]

    wanted = set()

    for name in names:
        if name.startswith("group:"):
            if name.removeprefix("group:") not in groups.GROUPS:
                print(f"No group named {name}, they are: {', '.join(groups.GROUPS)}")
                sys.exit(2)

            wanted.update([*groups.ALWAYS, *groups.GROUPS[name.removeprefix("group:")]])
            continue

        # A suite wins over a test of the same name, players is the suite and test_players the test
        suite = "website" if name == "site" else name
        found = [step for step in PLAN if step.suite == suite] or [step for step in PLAN if name in (step.name, step.name.removeprefix("test_"))]

        if not found:
            print(f"No suite or test named {name}, the suites are: {', '.join(sorted({step.suite for step in PLAN}))}")
            sys.exit(2)

        wanted.update(step.name for step in found)

    needed = {step.needs for step in PLAN if step.name in wanted and step.needs}

    return [step for step in PLAN if step.name in wanted or (step.gives and step.gives in needed)]


def left_open(name):
    """A connection that stays inside a transaction does all its later work in it, and nobody sees that until it ends or it is lost."""
    idle = f"FROM pg_stat_activity WHERE datname ~ '^{DATABASE}(_node[0-9])?$' AND state LIKE 'idle in transaction%'"
    held = "now() - xact_start > interval '2 seconds'"
    ending = time.monotonic() + 3

    # Work that is on its way right now may be between two statements
    while (found := sql("postgres", f"SELECT pid || ': ' || left(query, 300) {idle} AND {held} LIMIT 1")) and time.monotonic() < ending:
        time.sleep(0.5)

    check(not found, f"after {name} a connection stays inside a transaction, its last statement: {found}")


def run(steps):
    results = {}
    total = time.monotonic()

    for step in steps:
        running["test"] = step.name
        started = time.monotonic()
        result = step.test(*results[step.needs]) if step.needs else step.test()

        if step.gives:
            results[step.gives] = result

        print(f"  {step.name:<32} {time.monotonic() - started:6.1f} s", flush=True)
        left_open(step.name)

    running["test"] = ""
    print(f"ok, {len(steps)} tests in {time.monotonic() - total:.0f} s")


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        sys.exit(2)

    if wrong := groups.missing([step.name for step in PLAN], {step.name for step in PLAN if step.named}):
        print(f"The groups of the tests don't fit the plan: {wrong}")
        sys.exit(2)

    if sys.argv[1] == "--part":
        print(*groups.of_part(sys.argv[2]))
        return

    names = sys.argv[2:] + ([os.environ["E2E_ONLY"]] if os.environ.get("E2E_ONLY") else [])
    steps = pick(names)

    subprocess.run(["dropdb", *ADMIN, "--if-exists", DATABASE], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["createdb", *ADMIN, "-E", "UTF8", "-T", "template0", DATABASE], check=True)

    if WITH_SCYLLA:
        cql(f"DROP KEYSPACE IF EXISTS {SCYLLA_KEYSPACE}")

    google = http.server.ThreadingHTTPServer(("127.0.0.1", GOOGLE_PORT), FakeGoogle)
    threading.Thread(target=google.serve_forever, daemon=True).start()
    socketserver.ThreadingTCPServer.allow_reuse_address = True
    paddle = billing.start_paddle()
    alerts.start_receiver()
    operations.start_fake()
    jams.start_itch()
    amazon.start_amazon()
    smtp = socketserver.ThreadingTCPServer(("127.0.0.1", SMTP_PORT), FakeSmtp)
    smtp.daemon_threads = True
    threading.Thread(target=smtp.serve_forever, daemon=True).start()

    # The main reaches its databases through proxies, the fault tests cut and hang them there
    proxies["database"] = FaultProxy(DATABASE_PROXY_PORT, 5432)
    proxies["scylla"] = FaultProxy(SCYLLA_PROXY_PORT, SCYLLA_PORT)

    environment = {
        **os.environ,
        "DATABASE_URL": f"postgresql://postgres@127.0.0.1:{DATABASE_PROXY_PORT}/{DATABASE}",
        "ANSEKAI_PORT": str(PORT),
        "ANSEKAI_PUBLIC_URL": PUBLIC,
        "ANSEKAI_FRONTEND_SECRET": FRONTEND_SECRET,
        "ANSEKAI_SETUP_TOKEN": SETUP_TOKEN,
        "ANSEKAI_NODE_NAME": MAIN_NAME,
        "GOOGLE_CLIENT_ID": CLIENT_ID,
        "GOOGLE_CLIENT_SECRET": "test-secret",
        "GOOGLE_TOKEN_URL": f"http://127.0.0.1:{GOOGLE_PORT}/token",
        "GOOGLE_KEYS_URL": f"http://127.0.0.1:{GOOGLE_PORT}/certs",
        "ITCH_URL": f"http://127.0.0.1:{jams.ITCH_PORT}",
        "ANSEKAI_LOGIN": "true",  # The .env of a developer can close signing in, the tests need it open
        "ANSEKAI_ADMIN_SECOND_STEP": "false",  # The admin of the tests signs in with a password alone, the tests of admin_gate have servers that ask for everything
        "ANSEKAI_SECRET_KEY_FILE": SECRET_KEY,  # The secrets of site_settings are locked in the tests too
        # Mails go to the server of the tests, never to the real one a developer put in .env
        "ANSEKAI_SMTP_HOST": "127.0.0.1",
        "ANSEKAI_SMTP_PORT": str(SMTP_PORT),
        "ANSEKAI_SMTP_SECURITY": "none",
        "ANSEKAI_SMTP_USERNAME": "",
        "ANSEKAI_SMTP_PASSWORD": "",
        "ANSEKAI_MAIL_FROM": "Ansekai <no-reply@ansekai.test>",
        "ANSEKAI_MAIL_REPLY_TO": "support@ansekai.test",
        "ANSEKAI_STATUS_MINUTE": "1",  # The status counts every second, the tests can't wait for minutes
        "ANSEKAI_GUEST_SWEEP": "1",  # Idle guests go at every tick, not once an hour
        "ANSEKAI_KEEP_DELETED": "0",  # Bytes of deleted files go with the next sweep, not after two days
        "ANSEKAI_FILE_CHECK": "5",  # The files are compared with the database all the time, not once a day
        **billing.environment(),  # Payments go to the Paddle of the tests
        **alerts.environment(),  # Alerts go to the Discord and the Telegram of the tests
        **operations.environment(),  # GitHub, the stores and AWS are fakes of the tests
        **office_log.environment(),  # The log of changes looks at itself every two seconds
        **metrics.environment(),  # A minute of the graphs is a second
        **faults.environment(),  # A query gives up after a few seconds
        **amazon.ENVIRONMENT,  # Mails from addresses of ours go to the Amazon of the tests
        **game_mail.environment(),  # The mail accounts of games lead to the mail server of the tests
    }

    # The releases the main gives its members, the test of releases writes them
    releases = tempfile.TemporaryDirectory()
    environment.update({"ANSEKAI_RELEASES_PATH": releases.name, "ANSEKAI_RELEASE_STATE": f"{releases.name}/state",
                        "ANSEKAI_RELEASE_KEYS": f"{releases.name}/release-keys.json", "ANSEKAI_UPDATE_PATH": f"{releases.name}/update",
                        # No root key, like on a server that never took a release: the tests of the office put one there. A main asks the others every second
                        "ANSEKAI_ROOT_KEY": f"{releases.name}/root.pub", "ANSEKAI_OFFICE_FILE": f"{releases.name}/office.json",
                        "ANSEKAI_OFFICE_CHECK": "1",
                        "ANSEKAI_COPIES_PATH": f"{releases.name}/out", "ANSEKAI_COPY_TOKEN": f"{releases.name}/copy.token", "ANSEKAI_ROOT_PATH": f"{releases.name}/etc",
                        "ANSEKAI_LIFE_CHECK": "1",
                        "ANSEKAI_ROLLOUT_CHECK": "1", "ANSEKAI_MEMBERS_FILE": f"{releases.name}/members"})

    certificate = tempfile.TemporaryDirectory()
    subprocess.run(["openssl", "req", "-x509", "-newkey", "ec", "-pkeyopt", "ec_paramgen_curve:prime256v1", "-nodes", "-days", "1",
                    "-subj", "/CN=localhost", "-keyout", f"{certificate.name}/key.pem", "-out", f"{certificate.name}/cert.pem"],
                   check=True, stderr=subprocess.DEVNULL)

    environment.update({
        "ANSEKAI_TLS_CERT": f"{certificate.name}/cert.pem",
        "ANSEKAI_TLS_KEY": f"{certificate.name}/key.pem",
        "ANSEKAI_TLS_PORT": str(TLS_PORT),
        "ANSEKAI_TCP_PORT": str(TCP_PORT),
        "ANSEKAI_UDP_PORT": str(UDP_PORT),
        "ANSEKAI_GOSSIP_PORT": str(GOSSIP_PORT),
        "ANSEKAI_PEER_PORT": str(PEER_PORT),
        "ANSEKAI_INSECURE_NETWORK": "true",  # Every server of the tests is plain HTTP on this machine
        "ANSEKAI_SCYLLA_HOSTS": "127.0.0.1" if WITH_SCYLLA else "",
        "ANSEKAI_SCYLLA_PORT": str(SCYLLA_PROXY_PORT),
        "ANSEKAI_SCYLLA_KEYSPACE": SCYLLA_KEYSPACE,
    })

    files = tempfile.TemporaryDirectory()
    environment["ANSEKAI_STORAGE_PATH"] = files.name
    cache_files = tempfile.TemporaryDirectory()
    environment["ANSEKAI_CACHE_PATH"] = cache_files.name
    environment["ANSEKAI_CACHE_MEMORY"] = "3"  # Megabytes, small enough to fill

    server_environment.update(environment)
    server = subprocess.Popen([sys.argv[1]], env=environment)
    server_process["pid"] = server.pid
    server_process["process"] = server  # A test that kills the main starts another one here

    try:
        wait_for_server()
        run(steps)
    finally:
        stop_nodes()
        server_process["process"].terminate()
        server_process["process"].wait()
        google.shutdown()
        paddle.shutdown()
        time.sleep(0.2)
        subprocess.run(["dropdb", *ADMIN, "--if-exists", "--force", DATABASE], stdout=subprocess.DEVNULL)

        if WITH_SCYLLA:
            cql(f"DROP KEYSPACE IF EXISTS {SCYLLA_KEYSPACE}")


if __name__ == "__main__":
    main()
