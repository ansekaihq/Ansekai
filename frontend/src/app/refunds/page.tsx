import type { Metadata } from "next";
import { Suspense } from "react";

import { LegalPage, legalMetadata } from "@/components/legal/legal-page";

export async function generateMetadata({ searchParams }: PageProps<"/refunds">): Promise<Metadata> {
  return legalMetadata("refunds", ((await searchParams) as { lang?: string }).lang);
}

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
