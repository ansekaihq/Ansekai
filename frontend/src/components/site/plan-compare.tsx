import { planFeatures, plans } from "@/lib/site-data";

import styles from "./plan-compare.module.css";

function Cell({ value }: { value: string | boolean }) {
  if (value === true) {
    return <span className={styles.yes}>✓<i className={styles.hidden}>Included</i></span>;
  }

  if (value === false) {
    return <span className={styles.no}>–<i className={styles.hidden}>Not included</i></span>;
  }

  return value;
}

export function PlanCompare() {
  return (
    <div className={styles.frame}>
      <table className={styles.table}>
        <caption className={styles.hidden}>What each plan includes</caption>
        <thead>
          <tr>
            <th scope="col">Compare plans</th>
            {plans.map((plan) => (
              <th key={plan.name} scope="col">
                {plan.name}
              </th>
            ))}
          </tr>
        </thead>
        <tbody>
          {planFeatures.map((feature) => (
            <tr key={feature.name}>
              <th scope="row">{feature.name}</th>
              {feature.values.map((value, index) => (
                <td key={index}>
                  <Cell value={value} />
                </td>
              ))}
            </tr>
          ))}
        </tbody>
      </table>
    </div>
  );
}
