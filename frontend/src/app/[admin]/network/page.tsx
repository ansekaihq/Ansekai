import type { Metadata } from "next";
import { cookies, headers } from "next/headers";
import { notFound, redirect } from "next/navigation";
import { Suspense } from "react";

import { adminNetwork, adminState } from "@/lib/site-fetch";

import { AdminPanel } from "../admin-panel";

export const metadata: Metadata = {
  title: "Admin · Ansekai",
  robots: { index: false, follow: false },
};

// The proxy already sent everyone else to the 404 page, this asks again in case it ever doesn't
async function Admin({ params }: { params: Promise<{ admin: string }> }) {
  const { admin } = await params;
  const cookie = (await cookies()).toString();
  const client = (await headers()).get("x-ansekai-client");
  const [state, network] = await Promise.all([adminState(admin, cookie, client), adminNetwork(admin, cookie, client)]);

  // An admin without a second step sets it up on the first page
  if (state?.secondStep === false) {
    redirect(`/${admin}`);
  }

  if (!state || !network) {
    notFound();
  }

  return <AdminPanel state={state} tab="network" network={network} />;
}

export default function AdminPage({ params }: PageProps<"/[admin]/network">) {
  return (
    <Suspense fallback={null}>
      <Admin params={params} />
    </Suspense>
  );
}
