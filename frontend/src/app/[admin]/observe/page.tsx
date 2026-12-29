import type { Metadata } from "next";
import { Suspense } from "react";

import { AdminPage } from "../admin-page";

export const metadata: Metadata = {
  title: "Admin · Ansekai",
  robots: { index: false, follow: false },
};

export default function Page({ params }: PageProps<"/[admin]/observe">) {
  return (
    <Suspense fallback={null}>
      <AdminPage params={params} tab="observe" />
    </Suspense>
  );
}
