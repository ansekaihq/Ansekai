import type { Metadata } from "next";
import { Suspense } from "react";

import { LegalPage, legalMetadata } from "@/components/legal/legal-page";

export async function generateMetadata({ searchParams }: PageProps<"/privacy">): Promise<Metadata> {
  return legalMetadata("privacy", ((await searchParams) as { lang?: string }).lang);
}

export default function Page({ searchParams }: PageProps<"/privacy">) {
  return (
    <Suspense fallback={null}>
      <Document searchParams={searchParams as Promise<{ lang?: string }>} />
    </Suspense>
  );
}

async function Document({ searchParams }: { searchParams: Promise<{ lang?: string }> }) {
  const { lang } = await searchParams;

  return <LegalPage document="privacy" asked={lang} />;
}
