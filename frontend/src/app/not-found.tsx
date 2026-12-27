import type { Metadata } from "next";

import { MissingPage } from "@/components/site/missing-page";

export const metadata: Metadata = {
  title: "Page not found · Ansekai",
};

export default function NotFound() {
  return <MissingPage />;
}
