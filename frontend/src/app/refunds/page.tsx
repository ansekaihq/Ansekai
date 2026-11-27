import type { Metadata } from "next";
import { Suspense } from "react";

import { LegalPage } from "@/components/legal/legal-page";

export const metadata: Metadata = {
  title: "Refund Policy · Ansekai",
};

export default function Page({ searchParams }: PageProps<"/refunds">) {
  return (
    <Suspense fallback={null}>
      <Document searchParams={searchParams as Promise<{ lang?: string }>} />
    </Suspense>
  );
}

async function Document({ searchParams }: { searchParams: Promise<{ lang?: string }> }) {
  const { lang } = await searchParams;

  return <LegalPage document="refunds" asked={lang} />;
}
