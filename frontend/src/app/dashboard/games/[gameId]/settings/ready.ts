// The address from Ansekai as the main server knows it: what may go out in a day, who gets tests, and why nothing goes
export type Tester = { address: string; own: boolean; state: "confirmed" | "invited" | "late"; left: number; again?: boolean };

export type ReadyMail = {
  open: true;
  domain: string;
  name: string | null;
  used: boolean;
  day: number;
  textsDay: number;
  sent: number;
  sentHere: number;
  tests: number;
  testsDay: number;
  full: boolean;
  stopped: "texts" | "all" | null;
  stoppedWhy: string | null;
  testers: Tester[];
  request: { wanted: number; status: "pending" | "approved" | "rejected"; granted: number | null } | null;
  dollarsPerThousand: number;
};

// Nothing at all where the admin didn't turn it on, or where the main server is older
export async function askReady(gameId: string): Promise<ReadyMail | null> {
  try {
    const response = await fetch(`/api/mail/ready?game=${gameId}`);
    const answer = response.ok ? await response.json() : null;

    return answer?.open ? answer : null;
  } catch {
    return null;
  }
}

export const readersOf = (ready: ReadyMail | null) => ready?.testers.filter((tester) => tester.state === "confirmed") ?? [];
