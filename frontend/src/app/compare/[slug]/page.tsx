import type { Metadata } from "next";

import { Article, articleMetadata, articleSlugs } from "@/components/pages/article";

// Built once into plain HTML and the same for everybody, the build fails when something here asks for a header, a cookie or the backend
export const ensureStatic = "navigation";

// A click waits for the finished page instead of a placeholder: a Suspense around the text would put it behind a script
export const instant = false;

export function generateStaticParams() {
  return articleSlugs("compare");
}

export async function generateMetadata({ params }: PageProps<"/compare/[slug]">): Promise<Metadata> {
  return articleMetadata("compare", (await params).slug);
}

export default async function Page({ params }: PageProps<"/compare/[slug]">) {
  return <Article group="compare" slug={(await params).slug} />;
}
