import { Fragment } from "react";

import { legalPaths, type LegalDocument } from "@/lib/legal";

// A sentence with {terms}, {privacy} or {refunds} in it, each one a link to its page in a new tab so a form isn't lost
export function LegalLinks({ text, names }: { text: string; names: Record<LegalDocument, string> }) {
  return (
    <>
      {text.split(/(\{terms\}|\{privacy\}|\{refunds\})/).map((part, index) => {
        const document = part.slice(1, -1) as LegalDocument;

        return part.startsWith("{") && document in legalPaths ? (
          <a key={index} href={legalPaths[document]} target="_blank" rel="noopener">
            {names[document]}
          </a>
        ) : (
          <Fragment key={index}>{part}</Fragment>
        );
      })}
    </>
  );
}
