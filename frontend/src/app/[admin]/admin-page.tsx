import { cookies, headers } from "next/headers";
import { notFound, redirect } from "next/navigation";

import { adminNetwork, adminState } from "@/lib/site-fetch";

import { AdminPanel, type Tab } from "./admin-panel";
import { SecondStepGate } from "./second-step-gate";
import { UnlockScreen } from "./unlock";

/**
 * What every page of the admin side shows. The proxy already sent everyone else to the 404 page, this asks again in case it ever doesn't.
 * An admin without a second step sets it up on the first page, and a session that is locked sees the way to open it and nothing else
 */
export async function AdminPage({ params, tab }: { params: Promise<{ admin: string }>; tab: Tab }) {
  const { admin } = await params;
  const cookie = (await cookies()).toString();
  const client = (await headers()).get("x-ansekai-client");
  const state = await adminState(admin, cookie, client);

  if (!state) {
    notFound();
  }

  if (state.locked) {
    return <UnlockScreen state={state} />;
  }

  if (state.secondStep === false) {
    if (tab !== "site") {
      redirect(`/${admin}`);
    }

    return <SecondStepGate adminPath={state.adminPath} language={state.language} />;
  }

  if (tab !== "network") {
    return <AdminPanel state={state} tab={tab} />;
  }

  const network = await adminNetwork(admin, cookie, client);

  if (!network) {
    notFound();
  }

  return <AdminPanel state={state} tab="network" network={network} />;
}
