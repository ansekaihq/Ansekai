"use client";

import { LostPage } from "@/components/site/lost-page";
import { useWords } from "@/components/site/use-language";

export default function Error({ retry }: { error: unknown; retry: () => void }) {
  const words = useWords().lost;

  return (
    <LostPage
      code={words.errorCode}
      title={words.errorTitle}
      text={words.errorText}
      go={words.go}
      warm
      ways={[
        { title: words.retry, text: words.retryText, icon: "retry", tone: "brand", onClick: () => retry() },
        { title: words.home, text: words.homeText, icon: "home", tone: "green", href: "/" },
        { title: words.panel, text: words.panelText, icon: "panel", tone: "pink", href: "/dashboard" },
      ]}
    />
  );
}
