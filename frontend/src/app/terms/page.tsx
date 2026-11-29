import type { Metadata } from "next";
import { Suspense } from "react";

import { LegalPage, legalMetadata } from "@/components/legal/legal-page";

export async function generateMetadata({ searchParams }: PageProps<"/terms">): Promise<Metadata> {
  return legalMetadata("terms", ((await searchParams) as { lang?: string }).lang);
}

export default function Page({ searchParams }: PageProps<"/terms">) {
  return (
    <Suspense fallback={null}>
      <Document searchParams={searchParams as Promise<{ lang?: string }>} />
    </Suspense>
  );
}

async function Document({ searchParams }: { searchParams: Promise<{ lang?: string }> }) {
  const { lang } = await searchParams;

  return <LegalPage document="terms" asked={lang} />;
}
