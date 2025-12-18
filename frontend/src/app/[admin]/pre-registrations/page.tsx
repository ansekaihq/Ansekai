import type { Metadata } from "next";
import { cookies, headers } from "next/headers";
import { notFound } from "next/navigation";
import { Suspense } from "react";

import { adminState } from "@/lib/site-fetch";

import { AdminPanel } from "../admin-panel";

export const metadata: Metadata = {
  title: "Admin · Anteiku",
  robots: { index: false, follow: false },
};

// The proxy already sent everyone else to the 404 page, this asks again in case it ever doesn't
async function Admin({ params }: { params: Promise<{ admin: string }> }) {
  const { admin } = await params;
  const state = await adminState(admin, (await cookies()).toString(), (await headers()).get("x-anteiku-client"));

  if (!state) {
    notFound();
  }

  return <AdminPanel state={state} tab="pre-registrations" />;
}

export default function AdminPage({ params }: PageProps<"/[admin]/pre-registrations">) {
  return (
    <Suspense fallback={null}>
      <Admin params={params} />
    </Suspense>
  );
}
